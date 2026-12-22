-- LuaJIT port of test_desktop_helpers.py.
local here = debug.getinfo(1, "S").source:match("^@(.*)/[^/]+$") or "."
local root = here .. "/../../../.."
package.path = root .. "/tests/vendor/?/init.lua;" .. root .. "/tests/vendor/?.lua;" .. here .. "/?.lua;" .. package.path
local T = require("tam_test")
local P = require("tam_test.process")
local H = require("helpers")
local S = T.suite("tam-desktop-helpers")
local STUB_NAMES = { "qs", "tam-dock", "timedatectl", "busctl", "setsid", "tam-app",
  "tam-launch-terminal", "xdg-terminal-exec", "codex", "mise", "wpctl",
  "pactl", "pgrep", "match-machine", "systemctl" }
local function with_ctx(fn)
  T.with_tempdir(function(dir)
    local c = H.make_ctx(dir, { stub = H.DESKTOP_STUB, stub_names = STUB_NAMES })
    fn(c)
  end)
end
local function trim(s) return H.trim(s) end
local function exists(p) return P.run({ "test", "-e", p }).code == 0 end
local function read(p) return P.read(p) end
local function write(p, s) P.write(p, s) end
local function mkdirp(p) P.run({ "mkdir", "-p", p }) end

S.test("ipc missing host fails and quiet mode succeeds", function()
  with_ctx(function(c)
    local missing = c.root .. "/missing"
    local r = c.run("tam-shell", { "menu", "ping" }, { TAMLINUX_DOCK = missing })
    T.neq(r.code, 0)
    T.contains(r.stderr, "dock not found")
    r = c.run("tam-shell", { "-q", "menu", "ping" }, { TAMLINUX_DOCK = missing })
    T.eq({ r.code, r.stdout, r.stderr }, { 0, "", "" })
    T.eq(c.calls("qs"), {})
  end)
end)

S.test("selection preserves unicode options and cleans result files", function()
  with_ctx(function(c)
    local options = { "󰢌\tA label\tDetails", 'Quotes " and spaces', "東京" }
    local args = { "tam-menu-select" }
    -- run_command equivalent: tam-menu-select is the command itself
    local argv = { "Choose \"one\"" }
    for _, o in ipairs(options) do argv[#argv + 1] = o end
    argv[#argv + 1] = "--"; argv[#argv + 1] = "--width"; argv[#argv + 1] = "520"
    argv[#argv + 1] = "--maxheight"; argv[#argv + 1] = "480"
    local r = c.run("tam-menu-select", argv, { TEST_MENU_SELECTION = "東京" })
    T.eq({ r.code, r.stdout }, { 0, "東京" }, r.stderr)
    local payload = H.json.decode(c.calls("tam-dock")[1].args[3])
    T.eq(payload.options, options)
    T.eq(payload.prompt, 'Choose "one"')
    T.eq({ payload.width, payload.maxHeight }, { 520, 480 })
    T.eq(exists(payload.selectionFile), false)
    T.eq(exists(payload.doneFile), false)
  end)
end)

S.test("selection cancel does not change timezone", function()
  with_ctx(function(c)
    local r = c.run("tam-menu-timezone", {}, { TEST_MENU_CANCEL = "1" })
    T.neq(r.code, 0)
    T.eq(c.calls_args("timedatectl"), { { "list-timezones" } })
    T.eq(c.calls("busctl"), {})
  end)
end)

S.test("tam-shell routes clipboard commands to dock", function()
  with_ctx(function(c)
    for _, verb in ipairs({ "toggle", "summon", "hide", "clear", "status" }) do
      local r = c.run("tam-shell", { "clipboard", verb }, { TEST_DOCK_OUTPUT = "ok" })
      T.eq(r.code, 0, r.stderr)
      local calls = c.calls("tam-dock")
      T.eq(calls[#calls].args, { "clipboard", verb })
    end
    T.neq(c.run("tam-shell", { "clipboard", "unknownVerb" }).code, 0)
  end)
end)

S.test("timezone chain reads choices applies selection and confirms", function()
  with_ctx(function(c)
    local r = c.run("tam-menu-timezone", {}, { TEST_MENU_SELECTION = "America/New_York" })
    T.eq(r.code, 0, r.stderr)
    local payload = H.json.decode(c.calls("tam-dock")[1].args[3])
    T.eq(payload.options, { "UTC", "America/New_York" })
    T.eq(c.calls_args("timedatectl"), { { "list-timezones" }, { "set-timezone", "America/New_York" } })
    local bus = c.calls("busctl")[1].args
    T.eq(bus[9], "tamlinux-action")
    T.eq(bus[12], "Timezone is now set to America/New_York")
  end)
end)

S.test("timezone failure does not send success toast", function()
  with_ctx(function(c)
    local r = c.run("tam-menu-timezone", {}, { TEST_TIMEZONE_STATUS = "6" })
    T.eq(r.code, 6)
    T.eq(c.calls("busctl"), {})
  end)
end)

S.test("no agent is selected on a clean host", function()
  with_ctx(function(c)
    local r = c.run("tam-agent", { "--current" })
    T.eq({ r.code, r.stdout }, { 0, "" })
    r = c.run("tam-agent", { "--pick" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls("tam-dock")[1].args, { "menu", "summon", "setup.default.agent" })
    T.eq(c.calls("tam-launch-terminal"), {})
  end)
end)

S.test("agent launch preserves prompt arguments and work directory", function()
  with_ctx(function(c)
    c.choose_agent("codex")
    local work = c.home .. "/Work"
    mkdirp(work)
    local prompt = "--help; $(touch NEVER)\nnext line"
    local r = c.run("tam-agent", { "--prompt", prompt })
    T.eq(r.code, 0, r.stderr)
    local terminal = c.calls("tam-launch-terminal")[1]
    T.eq(terminal.args, { "--app-id=org.tamlinux.agent", "-e", "codex", "--approve-for-me", "--", prompt })
    T.eq(terminal.cwd, work)
    T.eq(c.calls("codex"), {})
    T.eq(exists(work .. "/NEVER"), false)
  end)
end)

S.test("unavailable or unsupported agent does not launch", function()
  with_ctx(function(c)
    for _, choice in ipairs({ "not-installed", "qs" }) do
      c.choose_agent(choice)
      T.neq(c.run("tam-agent", {}).code, 0)
      T.eq(c.calls("tam-launch-terminal"), {})
    end
  end)
end)

S.test("command presence checks all requested programs", function()
  with_ctx(function(c)
    T.eq(c.run("tam-cmd-present", { "codex", "qs" }).code, 0)
    T.neq(c.run("tam-cmd-present", { "qs", "absent" }).code, 0)
  end)
end)

S.test("retired openclaw selection never launches", function()
  with_ctx(function(c)
    for _, name in ipairs({ "openclaw", "tam-launch-openclaw" }) do
      P.run({ "cp", c.bin .. "/codex", c.bin .. "/" .. name })
    end
    c.choose_agent("openclaw")
    local selection = c.config .. "/tamlinux/defaults/agent"
    for _, flags in ipairs({ {}, { "--inline", "--prompt", "preserve this prompt" } }) do
      local r = c.run("tam-agent", flags)
      T.neq(r.code, 0)
      T.contains(r.stderr, "Unsupported default agent: openclaw")
      T.eq(P.run({ "test", "-e", c.root .. "/calls" }).code, 1)
      T.eq(read(selection), "openclaw\n")
    end
  end)
end)

S.test("agent default reader uses same xdg state and preserves unset", function()
  with_ctx(function(c)
    T.eq(c.run("tam-default-agent", {}).stdout, "")
    T.eq(exists(c.config .. "/tamlinux/defaults/agent"), false)
    c.choose_agent("codex")
    T.eq(c.run("tam-default-agent", {}).stdout, "codex\n")
    T.eq(c.run("tam-agent", { "--current" }).stdout, "codex\n")
    local fallback = c.home .. "/.config/tamlinux/defaults/agent"
    mkdirp(c.home .. "/.config/tamlinux/defaults")
    write(fallback, "pi\n")
    T.eq(c.run("tam-default-agent", {}, { XDG_CONFIG_HOME = "" }).stdout, "pi\n")
  end)
end)

S.test("user installed agent aliases select canonical values without mise", function()
  with_ctx(function(c)
    local directory = c.home .. "/.local/bin"
    mkdirp(directory)
    local aliases = { { "claude-code", "claude" }, { "open-code", "opencode" },
      { "github-copilot", "copilot" }, { "gemini-cli", "gemini" },
      { "oh-my-pi", "omp" }, { "muse-code", "muse" }, { "cursor", "cursor-agent" } }
    for _, pair in ipairs(aliases) do
      local alias, canonical = pair[1], pair[2]
      P.run({ "cp", c.bin .. "/codex", c.bin .. "/" .. canonical })
      P.run({ "ln", "-sf", c.bin .. "/" .. canonical, directory .. "/" .. canonical })
      local r = c.run("tam-default-agent", { alias })
      T.eq(r.code, 0, r.stderr)
      T.eq(c.run("tam-agent", { "--current" }).stdout, canonical .. "\n")
      T.eq(c.run("tam-default-agent", { "--installed", alias }).code, 0)
    end
    T.eq(c.calls("mise"), {})
  end)
end)

S.test("missing agent installation is presented as discrete argv", function()
  with_ctx(function(c)
    local r = c.run("tam-default-agent", { "codex" }, { TEST_MISE_WHERE_STATUS = "1" })
    T.eq(r.code, 0, r.stderr)
    local terminal = c.calls("tam-launch-terminal")[1].args
    local tail = { terminal[#terminal - 3], terminal[#terminal - 2], terminal[#terminal - 1], terminal[#terminal] }
    T.eq(tail, { "argv", "tam-default-agent", "--install", "codex" })
    T.eq(exists(c.config .. "/tamlinux/defaults/agent"), false)
    T.eq(c.calls("mise")[1].args, { "where", "codex" })
  end)
end)

S.test("failed install does not change existing selection", function()
  with_ctx(function(c)
    c.choose_agent("pi")
    local r = c.run("tam-default-agent", { "--install", "codex" }, { TEST_MISE_USE_STATUS = "2" })
    T.neq(r.code, 0)
    T.contains(r.stderr, "default agent is unchanged")
    T.eq(c.run("tam-default-agent", {}).stdout, "pi\n")
    T.eq(c.calls("mise")[1].args, { "use", "-g", "codex" })
    T.eq(c.calls("codex"), {})
    T.eq(c.calls("tam-launch-terminal"), {})
  end)
end)

S.test("successful install commits state then launches inline", function()
  with_ctx(function(c)
    c.choose_agent("pi")
    local r = c.run("tam-default-agent", { "--install", "codex" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.run("tam-default-agent", {}).stdout, "codex\n")
    T.eq(c.calls("codex")[1].args, { "--approve-for-me" })
    T.eq(c.calls("tam-launch-terminal"), {})
    local entries = P.run({ "ls", c.config .. "/tamlinux/defaults" }).stdout
    T.contains(entries, "agent")
    T.eq(trim(entries), "agent")
  end)
end)

S.test("retired agents reject installed or unbuilt stubs without effects", function()
  with_ctx(function(c)
    for _, name in ipairs({ "openclaw", "hermes" }) do
      write(c.bin .. "/" .. name, "#!/bin/bash\nmise use -g pipx:hermes-agent\n")
      P.run({ "chmod", "755", c.bin .. "/" .. name })
      c.choose_agent(name)
      for _, args in ipairs({ { name }, { "--installed", name }, { "--install", name } }) do
        T.neq(c.run("tam-default-agent", args).code, 0)
      end
      T.neq(c.run("tam-agent", { "--inline", "--prompt", "a; $(literal)" }).code, 0)
      T.eq(c.run("tam-default-agent", {}).stdout, name .. "\n")
      T.eq(P.run({ "test", "-e", c.root .. "/calls" }).code, 1)
    end
  end)
end)

S.test("invalid default agent requests fail without writes", function()
  with_ctx(function(c)
    for _, args in ipairs({ { "--install" }, { "--installed" }, { "unknown" }, { "codex", "extra" }, { "--installed", "codex", "extra" } }) do
      T.neq(c.run("tam-default-agent", args).code, 0)
    end
    T.eq(P.run({ "test", "-e", c.root .. "/calls" }).code, 1)
    T.eq(exists(c.config .. "/tamlinux/defaults/agent"), false)
  end)
end)

S.test("audio input selection moves existing streams with literal arguments", function()
  with_ctx(function(c)
    local source = "alsa_input.literal; $(touch NEVER)"
    local r = c.run("tam-audio-input-set-default", { "42", source }, { TEST_SOURCE_OUTPUTS = "17\tclient\n29\tother client" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls("wpctl")[1].args, { "set-default", "42" })
    T.eq(c.calls_args("pactl"), {
      { "set-default-source", source }, { "list", "short", "source-outputs" },
      { "move-source-output", "17", source }, { "move-source-output", "29", source },
    })
    T.eq(exists(c.home .. "/NEVER"), false)
    T.eq(exists(c.config), false)
  end)
end)

S.test("audio input selection retains best-effort behavior on provider failure", function()
  with_ctx(function(c)
    local r = c.run("tam-audio-input-set-default", { "42", "microphone" }, { TEST_AUDIO_STATUS = "1", TEST_SOURCE_OUTPUTS = "17\tclient" })
    T.eq(r.code, 0, r.stderr)
    T.eq(#c.calls("pactl"), 3)
    T.eq(exists(c.config), false)
  end)
end)

S.test("audio input selection rejects missing arguments without calls", function()
  with_ctx(function(c)
    for _, args in ipairs({ {}, { "42" }, { "", "microphone" }, { "42", "" } }) do
      T.neq(c.run("tam-audio-input-set-default", args).code, 0)
    end
    T.eq(P.run({ "test", "-e", c.root .. "/calls" }).code, 1)
  end)
end)

S.test("shell restart does not start inactive dock", function()
  with_ctx(function(c)
    local r = c.run("tam-restart-shell", {}, { TEST_ACTIVE_UNITS = "tamlinux-shell.service" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls_args("systemctl"), { { "--user", "is-active", "--quiet", "tamlinux-dock.service" } })
  end)
end)

S.test("shell restart restarts active dock", function()
  with_ctx(function(c)
    local r = c.run("tam-restart-shell", {}, { TEST_ACTIVE_UNITS = "tamlinux-dock.service" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls_args("systemctl"), {
      { "--user", "is-active", "--quiet", "tamlinux-dock.service" },
      { "--user", "restart", "tamlinux-dock.service" },
    })
  end)
end)

S.test("output selection moves apps but preserves dsp and easyeffects", function()
  with_ctx(function(c)
    local sink = "literal sink; $(touch NEVER)"
    local streams = "Sink Input #12\n\tapplication.name = \"Browser\"\n"
      .. "Sink Input #13\n\tnode.name = \"tamlinux_speaker_tuning_output\"\n"
      .. "Sink Input #14\n\tapplication.name = \"EasyEffects\"\n"
      .. "Sink Input #15\n\tapplication.name = \"Music\"\n"
    local r = c.run("tam-audio-output-set-default", { "42", sink }, c.audio_env({ ["list sink-inputs"] = streams }))
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls("wpctl")[1].args, { "set-default", "42" })
    T.eq(c.calls_args("pactl"), {
      { "set-default-sink", sink }, { "list", "sink-inputs" },
      { "move-sink-input", "12", sink }, { "move-sink-input", "15", sink },
    })
    T.eq(exists(c.home .. "/NEVER"), false)
  end)
end)

S.test("output selection missing args and best-effort failure", function()
  with_ctx(function(c)
    for _, args in ipairs({ {}, { "42" }, { "", "sink" }, { "42", "" } }) do
      T.neq(c.run("tam-audio-output-set-default", args).code, 0)
    end
    T.eq(P.run({ "test", "-e", c.root .. "/calls" }).code, 1)
    T.eq(c.run("tam-audio-output-set-default", { "42", "sink" }, { TEST_AUDIO_STATUS = "1" }).code, 0)
  end)
end)

S.test("output resolver keeps selected physical output", function()
  with_ctx(function(c)
    local r = c.run("tam-audio-output-sink", {}, c.audio_env({ ["get-default-sink"] = "alsa_output.headphones" }))
    T.eq(r.stdout, "alsa_output.headphones\n")
    T.eq(#c.calls("pactl"), 1)
  end)
end)

S.test("output resolver follows tuning and easyeffects", function()
  with_ctx(function(c)
    for _, pair in ipairs({
      { "tamlinux_speaker_tuning", 'node.name = "tamlinux_speaker_tuning_output"' },
      { "easyeffects_sink", 'application.name = "EasyEffects"' },
    }) do
      local sink, property_line = pair[1], pair[2]
      local response = {
        ["list sink-inputs"] = "Sink Input #1\n\tSink: 7\n\t" .. property_line,
        ["list sinks short"] = "7\talsa_output.speakers\tother",
      }
      local r = c.run("tam-audio-output-sink", { sink }, c.audio_env(response))
      T.eq(r.stdout, "alsa_output.speakers\n")
      T.eq(r.code, 0, r.stderr)
    end
  end)
end)

S.test("output resolver idle and no default fallback", function()
  with_ctx(function(c)
    T.eq(c.run("tam-audio-output-sink", { "idle_dsp" }).stdout, "idle_dsp\n")
    T.eq(c.run("tam-audio-output-sink", {}, { TEST_AUDIO_STATUS = "1" }).stdout, "\n")
  end)
end)

local function fixture_tuning(c)
  local data = c.root .. "/audio-data"
  P.run({ "cp", "-r", c.prefix .. "/share/tamlinux/audio", data })
  local shipped = data .. "/tunings"
  P.run({ "rm", "-rf", shipped })
  local tuning = shipped .. "/fixture"
  mkdirp(tuning)
  write(tuning .. "/tuning.conf", 'description="Fixture speakers"\nmatch_command="' .. c.bin .. '/match-machine"\nsink_pattern="^alsa_output.speakers$"\n')
  write(tuning .. "/filter-chain.conf", 'target.object = "@SPEAKER_SINK@"\n')
  c.write_stub("ls", H.DESKTOP_STUB)
  c.write_stub("sleep", H.DESKTOP_STUB)
  return data
end
local function tuning_env(c, data, extra)
  local responses = {
    ["list sinks short"] = "1\talsa_output.speakers\n2\ttamlinux_speaker_tuning",
    ["get-default-sink"] = "alsa_output.headphones",
    ["list sink-inputs"] = "Sink Input #3\n\tSink: 1\n\tnode.name = \"tamlinux_speaker_tuning_output\"",
  }
  if extra then for k, v in pairs(extra) do responses[k] = v end end
  local env = c.audio_env(responses)
  env.TAMLINUX_AUDIO_DATA = data
  env.XDG_STATE_HOME = c.root .. "/state"
  return env
end
local function merge_env(a, b)
  local out = {}
  for k, v in pairs(a) do out[k] = v end
  for k, v in pairs(b) do out[k] = v end
  return out
end

S.test("availability uses tuning but keeps unported devices", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local sinks = "Sink #1\n\tName: alsa_output.speakers\n"
      .. "Sink #2\n\tName: alsa_output.headphones\n\tPorts:\n"
      .. "\t\theadphone: Headphones (not available)\n\tActive Port: headphone\n"
      .. "Sink #3\n\tName: bluetooth.speaker\n"
      .. "Sink #4\n\tName: alsa_output.hdmi\n\tPorts:\n"
      .. "\t\thdmi: HDMI (available)\n\tActive Port: hdmi\n"
    local r = c.run("tam-audio-sink-availability", {}, tuning_env(c, data, { ["list sinks"] = sinks }))
    T.eq(r.stdout, "alsa_output.speakers\t0\nalsa_output.headphones\t0\nbluetooth.speaker\t1\nalsa_output.hdmi\t1\n")
    T.eq(c.calls("systemctl"), {})
    T.eq(exists(c.config), false)
  end)
end)

S.test("tuning packaged data and read-only no match", function()
  with_ctx(function(c)
    T.eq(exists(c.prefix .. "/share/tamlinux/audio/LICENSE"), true)
    T.contains(read(c.prefix .. "/share/tamlinux/audio/tunings/dell-xps-2026/filter-chain.conf"), "tamlinux_speaker_tuning")
    local data = c.root .. "/empty-data"
    mkdirp(data .. "/tunings")
    local r = c.run("tam-audio-tuning", { "on" }, { TAMLINUX_AUDIO_DATA = data })
    T.eq(r.code, 0, r.stderr)
    T.contains(r.stdout, "No speaker tuning matches")
    T.eq(P.run({ "test", "-e", c.root .. "/calls" }).code, 1)
    T.eq(exists(c.config), false)
  end)
end)

S.test("tuning read-only fronted uses owned sink name", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local r = c.run("tam-audio-tuning", { "fronted-sink" }, tuning_env(c, data))
    T.eq(r.stdout, "alsa_output.speakers\n")
    T.eq(c.calls("systemctl"), {})
    T.eq(exists(c.config), false)
  end)
end)

S.test("tuning on preserves prior files and uses owned service", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local prior = c.config .. "/pipewire/tamlinux-speaker-tuning.conf"
    mkdirp(c.config .. "/pipewire")
    write(prior, "prior user file")
    local inherited = c.config .. "/pipewire/omarchy-speaker-tuning.conf"
    write(inherited, "untouched inherited file")
    local r = c.run("tam-audio-tuning", { "on" }, tuning_env(c, data))
    T.eq(r.code, 0, r.stderr)
    T.contains(r.stdout, "Speakers now play through the tuning")
    local rec = c.root .. "/state/tamlinux/audio-recovery"
    local backups = P.run({ "sh", "-c", "ls -d " .. rec .. "/tuning.* 2>/dev/null" }).stdout
    local blist = {}
    for line in (backups .. "\n"):gmatch("(.-)\n") do if line ~= "" then blist[#blist + 1] = trim(line) end end
    T.eq(#blist, 1)
    T.eq(read(blist[1] .. "/0"), "prior user file")
    T.eq(exists(blist[1] .. "/1.absent"), true)
    T.eq(read(inherited), "untouched inherited file")
    local fragment = c.config .. "/pipewire/tamlinux-speaker-tuning.conf.d/90-tuning.conf"
    T.eq(read(fragment), 'target.object = "alsa_output.speakers"\n')
    local unit = c.config .. "/systemd/user/tamlinux-speaker-tuning.service"
    T.contains(read(unit), "/usr/bin/pipewire -c tamlinux-speaker-tuning.conf")
    local calls = c.calls_args("systemctl")
    local found = false
    for _, a in ipairs(calls) do if a[1] == "--user" and a[2] == "restart" and a[3] == "tamlinux-speaker-tuning.service" then found = true end end
    T.eq(found, true)
    local any_omarchy = false
    for _, a in ipairs(calls) do if table.concat(a, " "):find("omarchy", 1, true) then any_omarchy = true end end
    T.eq(any_omarchy, false)
  end)
end)

S.test("tuning missing lv2 or backup failure cannot write", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local r = c.run("tam-audio-tuning", { "on" }, merge_env({ TEST_LV2_STATUS = "1" }, tuning_env(c, data)))
    T.neq(r.code, 0)
    T.eq(exists(c.config), false)
    local bad = false
    for _, a in ipairs(c.calls_args("systemctl")) do if a[2] ~= "is-active" and a[2] ~= "is-enabled" then bad = true end end
    T.eq(bad, false)
    local blocker = c.root .. "/blocked-state"
    write(blocker, "blocked")
    r = c.run("tam-audio-tuning", { "on" }, merge_env(tuning_env(c, data), { XDG_STATE_HOME = blocker }))
    T.neq(r.code, 0)
    T.eq(exists(c.config), false)
    bad = false
    for _, a in ipairs(c.calls_args("systemctl")) do if a[2] ~= "is-active" and a[2] ~= "is-enabled" then bad = true end end
    T.eq(bad, false)
  end)
end)

S.test("tuning failed link keeps snapshot and removes attempt", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local r = c.run("tam-audio-tuning", { "on" }, tuning_env(c, data, { ["list sink-inputs"] = "" }))
    T.neq(r.code, 0)
    T.eq(exists(c.config .. "/systemd/user/tamlinux-speaker-tuning.service"), false)
    local rec = P.run({ "sh", "-c", "ls -d " .. c.root .. "/state/tamlinux/audio-recovery/tuning.* 2>/dev/null" }).stdout
    T.neq(trim(rec), "")
    local found = false
    for _, a in ipairs(c.calls_args("pactl")) do
      if a[1] == "set-default-sink" and a[2] == "tamlinux_speaker_tuning" then found = true end
    end
    T.eq(found, false)
  end)
end)

S.test("tuning off preserves snapshot and unrelated filters", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local unit = c.config .. "/systemd/user/tamlinux-speaker-tuning.service"
    mkdirp(c.config .. "/systemd/user")
    write(unit, "previous unit")
    local unrelated = c.config .. "/pipewire/filter-chain.conf.d/user.conf"
    mkdirp(c.config .. "/pipewire/filter-chain.conf.d")
    write(unrelated, "user filter")
    local r = c.run("tam-audio-tuning", { "off" }, tuning_env(c, data, { ["list sinks short"] = "1\talsa_output.speakers" }))
    T.eq(r.code, 0, r.stderr)
    T.eq(exists(unit), false)
    local rec = P.run({ "sh", "-c", "ls -d " .. c.root .. "/state/tamlinux/audio-recovery/tuning.* 2>/dev/null | head -1" }).stdout
    T.eq(read(trim(rec) .. "/2"), "previous unit")
    T.eq(read(unrelated), "user filter")
  end)
end)

S.test("osd is best-effort without a provider", function()
  with_ctx(function(c)
    local message = 'quotes " and $(touch NEVER)\nnext line'
    local r = c.run("tam-osd", { "-i", "volume-high", "-m", message, "-p", "42" })
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls("qs"), {})
    T.eq(exists(c.home .. "/NEVER"), false)
  end)
end)

S.test("volume resolves physical sink clamps and unmutes", function()
  with_ctx(function(c)
    local responses = {
      ["get-default-sink"] = "alsa_output.headphones",
      ["get-sink-volume alsa_output.headphones"] = "Volume: front-left: 65536 / 98% / 0.00 dB",
      ["get-sink-mute alsa_output.headphones"] = "Mute: no",
    }
    local r = c.run("tam-audio-output-volume", { "raise" }, c.audio_env(responses))
    T.eq(r.code, 0, r.stderr)
    local calls = c.calls_args("pactl")
    local function has(list, item)
      for _, a in ipairs(list) do if pcall(T.eq, a, item) then return true end end
      return false
    end
    T.eq(has(calls, { "set-sink-mute", "alsa_output.headphones", "0" }), true)
    T.eq(has(calls, { "set-sink-volume", "alsa_output.headphones", "100%" }), true)
    r = c.run("tam-audio-output-volume", { "-200" }, c.audio_env(responses))
    T.eq(r.code, 0, r.stderr)
    T.eq(has(c.calls_args("pactl"), { "set-sink-volume", "alsa_output.headphones", "0%" }), true)
  end)
end)

S.test("volume mute debounce uses isolated runtime state", function()
  with_ctx(function(c)
    mkdirp(c.root .. "/runtime")
    write(c.root .. "/runtime/tam-audio-output-volume-mute-toggle.last", "999999999999999")
    local r = c.run("tam-audio-output-volume", { "mute-toggle" }, c.audio_env({ ["get-default-sink"] = "alsa_output.headphones" }))
    T.eq(r.code, 0, r.stderr)
    local found = false
    for _, a in ipairs(c.calls_args("pactl")) do if a[1] == "set-sink-mute" then found = true end end
    T.eq(found, false)
  end)
end)

S.test("output switch preserves mute and skips tuning hardware", function()
  with_ctx(function(c)
    local data = fixture_tuning(c)
    local sinks = {
      { index = 1, name = "alsa_output.speakers", ports = {} },
      { index = 2, name = "tamlinux_speaker_tuning", ports = {}, description = "Speakers", volume = { left = { value_percent = "100%" } } },
      { index = 3, name = "alsa_output.headphones", ports = {}, description = "Headphones", volume = { left = { value_percent = "30%" } } },
    }
    local env = tuning_env(c, data, {
      ["-f json list sinks"] = H.json.encode(sinks),
      ["get-default-sink"] = "alsa_output.headphones",
      ["get-sink-volume alsa_output.speakers"] = "Volume: left: 100 / 80% / 0 dB",
      ["get-sink-mute alsa_output.speakers"] = "Mute: yes",
    })
    local r = c.run("tam-audio-output-switch", {}, env)
    T.eq(r.code, 0, r.stderr)
    local found = false
    for _, a in ipairs(c.calls_args("pactl")) do
      if a[1] == "set-default-sink" and a[2] == "tamlinux_speaker_tuning" then found = true end
    end
    T.eq(found, true)
    local mute_found = false
    for _, a in ipairs(c.calls_args("pactl")) do if a[1] == "set-sink-mute" then mute_found = true end end
    T.eq(mute_found, false)
    T.eq(c.calls("qs"), {})
  end)
end)

S.test("audio restart healthy only uses recorded services", function()
  with_ctx(function(c)
    c.write_stub("sleep", H.DESKTOP_STUB)
    local r = c.run("tam-restart-audio", {})
    T.eq(r.code, 0, r.stderr)
    T.eq(c.calls("systemctl")[1].args, { "--user", "restart", "wireplumber.service", "pipewire.service", "pipewire-pulse.service" })
    T.eq(exists(c.config), false)
  end)
end)

S.test("usb default cleanup backs up both before selective edit", function()
  with_ctx(function(c)
    local installed = c.prefix .. "/bin/tam-restart-audio"
    local src = read(installed)
    local marker = "\nrestart_audio_services || true"
    local cut = src:find(marker, 1, true)
    if cut then src = src:sub(1, cut - 1) end
    local state = c.root .. "/state/wireplumber"
    mkdirp(state)
    local nodes = "default.configured.audio.sink=alsa_output.usb-test\ndefault.configured.audio.sink.1=alsa_output.usb-other\nkeep=alsa_output.internal\n"
    local routes = "alsa_card.usb-test=route\nalsa_card.pci-test=keep\n"
    write(state .. "/default-nodes", nodes)
    write(state .. "/default-routes", routes)
    local script = src .. "\nclear_usb_audio_defaults\n"
    local env = {}
    for k, v in pairs(c.env) do env[k] = v end
    env.XDG_STATE_HOME = c.root .. "/state"
    local r = P.run({ "/bin/bash", "-c", script }, { env = env, clear_env = true, cwd = c.home, timeout = 15 })
    T.eq(r.code, 0, r.stderr)
    T.eq(read(state .. "/default-nodes"), "keep=alsa_output.internal\n")
    T.eq(read(state .. "/default-routes"), "alsa_card.pci-test=keep\n")
    local bak = P.run({ "sh", "-c", "ls " .. state .. "/default-nodes.bak.* | head -1" }).stdout
    T.eq(read(trim(bak)), nodes)
    local bak2 = P.run({ "sh", "-c", "ls " .. state .. "/default-routes.bak.* | head -1" }).stdout
    T.eq(read(trim(bak2)), routes)
    write(state .. "/default-nodes", nodes)
    write(state .. "/default-routes", routes)
    P.run({ "rm", "-f", c.bin .. "/cp" })
    write(c.bin .. "/cp", "#!/usr/bin/lua\nos.exit(1)\n")
    P.run({ "chmod", "755", c.bin .. "/cp" })
    r = P.run({ "/bin/bash", "-c", script }, { env = env, clear_env = true, cwd = c.home, timeout = 15 })
    T.neq(r.code, 0)
    T.eq(read(state .. "/default-nodes"), nodes)
    T.eq(read(state .. "/default-routes"), routes)
  end)
end)

S.test("dock routing ignores legacy owner settings", function()
  with_ctx(function(c)
    local fake = c.bin .. "/tam-dock"
    write(fake, [=[
#!/usr/bin/lua
if os.getenv("TEST_DOCK_SLEEP") then os.execute("sleep 5") end
local log = os.getenv("TEST_DOCK_LOG")
if log then
  local f = io.open(log, "ab")
  local parts = {}
  for i = 1, #arg do parts[i] = '"' .. arg[i]:gsub('\\', '\\\\'):gsub('"', '\\"') .. '"' end
  f:write("[" .. table.concat(parts, ",") .. "]\n"); f:close()
end
local status = tonumber(os.getenv("TEST_DOCK_STATUS") or "0") or 0
local out = os.getenv("TEST_DOCK_OUTPUT") or "ok"
if status == 0 and out ~= "" then print(out) end
os.exit(status)
]=])
    P.run({ "chmod", "755", fake })
    local dock_log = c.root .. "/dock-calls.jsonl"
    local function dock_calls()
      local f = io.open(dock_log, "rb")
      if not f then return {} end
      local data = f:read("*a"); f:close()
      local out = {}
      for line in (data .. "\n"):gmatch("(.-)\n") do if line ~= "" then out[#out + 1] = H.json.decode(line) end end
      return out
    end
    mkdirp(c.config .. "/tamlinux/shell")
    write(c.config .. "/tamlinux/shell/owner", "quickshell\n")
    local routes = {
      { { "menu", "toggle", "apps" }, { "menu", "toggle", "apps" } },
      { { "menu", "summon" }, { "menu", "summon", "root" } },
      { { "menu", "ping" }, { "menu", "ping" } },
      { { "menu", "refresh" }, { "menu", "refresh" } },
      { { "menu", "status" }, { "menu", "status" } },
      { { "menu", "close" }, { "menu", "close" } },
      { { "menu", "open", '{"prompt":"Pick"}' }, { "menu", "open", '{"prompt":"Pick"}' } },
      { { "tamlinux.panels", "summon", "tamlinux.disk-speedtest" }, { "shell", "summon", "tamlinux.disk-speedtest" } },
      { { "tamlinux-shell", "toggle", "fred.clock" }, { "shell", "toggle", "fred.clock" } },
      { { "tamlinux-shell", "toggleBar" }, { "shell", "toggleBar" } },
      { { "tamlinux-shell", "setBarPosition", "bottom" }, { "shell", "setBarPosition", "bottom" } },
      { { "tamlinux-shell", "toggleBarTransparency" }, { "shell", "toggleBarTransparency" } },
      { { "tamlinux-shell", "togglePanelAt", "right", "1" }, { "shell", "togglePanelAt", "right", "1" } },
      { { "tamlinux-shell", "call", "tamlinux.network", "showQr" }, { "shell", "call", "tamlinux.network", "showQr" } },
      { { "tamlinux-shell", "refreshIndicators" }, { "shell", "refreshIndicators" } },
      { { "tamlinux.clock", "refresh" }, { "shell", "refreshIndicators" } },
      { { "fred.weather", "refresh" }, { "shell", "call", "fred.weather", "refresh" } },
      { { "fred.agents", "next" }, { "shell", "call", "fred.agents", "next" } },
      { { "osd", "close" }, { "osd", "close" } },
      { { "osd", "show", '{"icon":"volume"}' }, { "osd", "show", '{"icon":"volume"}' } },
      { { "notifications", "dismissOne" }, { "shell", "notifications", "dismissOne" } },
      { { "notifications", "dismiss", "Two words" }, { "shell", "notifications", "dismiss", "Two words" } },
    }
    for _, pair in ipairs(routes) do
      P.run({ "rm", "-f", dock_log })
      local args = pair[1]
      local res = c.run("tam-shell", args, { TAMLINUX_DOCK = fake, TEST_DOCK_LOG = dock_log })
      T.eq(res.code, 0, res.stderr)
      T.eq(trim(res.stdout), "ok")
      T.eq(dock_calls(), { pair[2] })
      T.eq(c.calls("qs"), {})
    end
    P.run({ "rm", "-f", dock_log })
    local planned = {
      { { "theme", "reload" }, "theme reload yet (planned: tam-twig ROADMAP 0.8.2)" },
      { { "imagepicker", "open" }, "imagepicker open yet" },
      { { "media", "sourceSwitch" }, "media sourceSwitch yet" },
      { { "background", "set" }, "background set yet" },
      { { "tamlinux-shell", "compositorRefresh" }, "unknown call: tamlinux-shell compositorRefresh" },
      { { "tamlinux.clock", "reset" }, "unknown call: tamlinux.clock reset" },
      { { "fred.weather", "refresh", "extra" }, "unknown call: fred.weather refresh extra" },
    }
    for _, pair in ipairs(planned) do
      local res = c.run("tam-shell", pair[1], { TAMLINUX_DOCK = fake, TEST_DOCK_LOG = dock_log })
      T.neq(res.code, 0)
      T.contains(res.stderr, pair[2])
      local qargs = { "-q" }
      for _, a in ipairs(pair[1]) do qargs[#qargs + 1] = a end
      local quiet = c.run("tam-shell", qargs, { TAMLINUX_DOCK = fake, TEST_DOCK_LOG = dock_log })
      T.eq({ quiet.returncode or quiet.code, quiet.stdout }, { 0, "" })
      T.contains(quiet.stderr, pair[2])
    end
    T.eq(dock_calls(), {})
    T.eq(c.calls("qs"), {})
    for _, flags in ipairs({ {}, { "-q" } }) do
      local args = {}
      for _, a in ipairs(flags) do args[#args + 1] = a end
      args[#args + 1] = "fred.workspaces"; args[#args + 1] = "resetIdle"
      local res = c.run("tam-shell", args, { TAMLINUX_DOCK = fake, TEST_DOCK_OUTPUT = "unknown" })
      T.eq(res.code, #flags == 0 and 1 or 0)
      T.eq(res.stdout, "")
      T.contains(res.stderr, "tam-dock cannot serve: shell call fred.workspaces resetIdle")
    end
    local res_fail = c.run("tam-shell", { "menu", "ping" }, { TAMLINUX_DOCK = fake, TEST_DOCK_STATUS = "1" })
    T.neq(res_fail.code, 0)
    T.contains(res_fail.stderr, "not running")
    local res_quiet = c.run("tam-shell", { "-q", "menu", "ping" }, { TAMLINUX_DOCK = fake, TEST_DOCK_STATUS = "1" })
    T.eq({ res_quiet.code, res_quiet.stdout, res_quiet.stderr }, { 0, "", "" })
    local res_to = c.run("tam-shell", { "menu", "ping" }, { TAMLINUX_DOCK = fake, TEST_DOCK_SLEEP = "1", TAMLINUX_SHELL_IPC_TIMEOUT = "0.05s" })
    T.neq(res_to.code, 0)
    T.contains(res_to.stderr, "not responding")
    P.run({ "rm", "-f", dock_log })
    local res_qs = c.run("tam-shell", { "menu", "ping" }, { TAMLINUX_SURFACE_OWNER = "quickshell", TAMLINUX_DOCK = fake, TEST_DOCK_LOG = dock_log })
    T.eq(res_qs.code, 0, res_qs.stderr)
    T.eq(dock_calls(), { { "menu", "ping" } })
    T.eq(c.calls("qs"), {})
  end)
end)

return S
