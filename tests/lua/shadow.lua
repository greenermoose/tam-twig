--- Lua bridge for the protocol-shadow evidence tests (replaces
--- shadow_driver.py). Loads src/desktop/protocol-shadow in-process and
--- exposes the same op-shaped results the old Python driver emitted.
local H = require("harness")

local S = {}
local ROOT = H.ROOT or "."
local shadow = assert(dofile(ROOT .. "/src/desktop/protocol-shadow"))
S.shadow = shadow

local function err_fields(e)
  if type(e) == "table" and e.name then
    return { ok = false, error = e.name, message = e.message or "" }
  end
  if type(e) == "table" and e.error then
    return { ok = false, error = e.error, message = e.message or "" }
  end
  return { ok = false, error = "ValueError", message = tostring(e) }
end

function S.consts()
  return { marker = shadow.MARKER, kinds = shadow.KINDS }
end

function S.database(path)
  local ok, db = pcall(shadow.database, path)
  if not ok then return err_fields(db) end
  db:close()
  return { ok = true }
end

-- One transaction per batch, as collect does: autocommit would sync the
-- database once per row.
local function insert_batch(db, statement, rows)
  db:exec("BEGIN")
  db:insert(statement, rows)
  db:exec("COMMIT")
end

function S.insert_records(dbpath, rows)
  local db = shadow.database(dbpath)
  local parsed = {}
  for _, row in ipairs(rows) do
    local rec = shadow.parse_record(row)
    if rec == nil then db:close(); return err_fields("non-record row") end
    parsed[#parsed + 1] = rec
  end
  insert_batch(db, "INSERT INTO records VALUES (?, ?, ?, ?, ?)", parsed)
  db:close()
  return { ok = true }
end

function S.insert_events(dbpath, events)
  local db = shadow.database(dbpath)
  insert_batch(db, "INSERT INTO events VALUES (?, ?, ?, ?, ?)", events)
  db:close()
  return { ok = true }
end

function S.update_payload(dbpath, cursor, row)
  local rec = shadow.parse_record(row)
  local db = shadow.database(dbpath)
  -- UPDATE through the generic insert path works: one bound row per stmt.
  local stmt_rows = { { rec[5], cursor } }
  db:exec("BEGIN")
  db:insert("UPDATE records SET payload=? WHERE cursor=?", stmt_rows)
  db:exec("COMMIT")
  db:close()
  return { ok = true }
end

function S.summarize(dbpath, now)
  local db = shadow.database(dbpath)
  local result = db:summarize(now)
  db:close()
  return { ok = true, result = result }
end

function S.count(dbpath)
  local db = shadow.database(dbpath)
  local n = db:count_records()
  db:close()
  return { ok = true, count = n }
end

function S.parse_record(row)
  local ok, rec = pcall(shadow.parse_record, row)
  if not ok then return err_fields(rec) end
  return { ok = true, record = rec }
end

function S.parse_compare(row_a, row_b)
  local a = shadow.parse_record(row_a)
  local b = shadow.parse_record(row_b)
  local equal = #a == #b
  if equal then
    for i = 1, #a do if a[i] ~= b[i] then equal = false; break end end
  end
  return { ok = true, equal = equal }
end

function S.timestamp(s)
  local ok, v = pcall(shadow.timestamp, s)
  if not ok then return err_fields(v) end
  return { ok = true, value = v }
end

function S.collect_sequence(dbpath, steps)
  local db = shadow.database(dbpath)
  local pending = {}
  for i, step in ipairs(steps) do pending[i] = step end
  local outcomes = {}
  local function fake_runner(_, outfile)
    local step = table.remove(pending, 1)
    if step and step.write then
      local f = assert(io.open(outfile, "wb"))
      f:write(step.write); f:close()
    end
    if step and step.raise_called_process then
      error({ name = "CalledProcessError",
        message = "Command exited " .. tostring(step.code or 1) }, 0)
    end
    return (step and step.code) or 0, (step and step.stderr) or ""
  end
  for _ in ipairs(steps) do
    local ok, res = pcall(function() return db:collect(fake_runner) end)
    if ok then
      outcomes[#outcomes + 1] = { result = res }
    else
      local f = err_fields(res)
      outcomes[#outcomes + 1] = { error = f.error, message = f.message }
    end
  end
  local n = db:count_records()
  db:close()
  return { ok = true, outcomes = outcomes, count = n }
end

-- op-shaped entry point mirroring the old driver protocol.
function S.dispatch(prog)
  local op = prog.op
  if op == "consts" then return S.consts()
  elseif op == "insert_records" then return S.insert_records(prog.db, prog.rows)
  elseif op == "insert_events" then return S.insert_events(prog.db, prog.events)
  elseif op == "update_payload" then
    return S.update_payload(prog.db, prog.cursor, prog.row)
  elseif op == "summarize" then return S.summarize(prog.db, prog.now)
  elseif op == "count" then return S.count(prog.db)
  elseif op == "parse_record" then return S.parse_record(prog.row)
  elseif op == "parse_compare" then return S.parse_compare(prog.row_a, prog.row_b)
  elseif op == "timestamp" then return S.timestamp(prog.s)
  elseif op == "database" then return S.database(prog.path)
  elseif op == "collect_sequence" then
    return S.collect_sequence(prog.db, prog.steps)
  end
  return { ok = false, error = "ValueError", message = "unknown op " .. tostring(op) }
end

return S
