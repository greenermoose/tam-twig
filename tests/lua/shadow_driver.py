# Data-driven bridge for the protocol-shadow evidence tests.
# stdin: {"op": ..., ...}. Prints one __EMIT__ JSON line.
import importlib.machinery
import importlib.util
import json
import os
import subprocess
import sys
from pathlib import Path

DESKTOP = os.environ.get("SHADOW_DESKTOP_DIR", "")
loader = importlib.machinery.SourceFileLoader(
    "protocol_shadow", os.path.join(DESKTOP, "protocol-shadow"))
spec = importlib.util.spec_from_loader(loader.name, loader)
shadow = importlib.util.module_from_spec(spec)
loader.exec_module(shadow)


def emit(value):
    sys.stdout.write("__EMIT__" + json.dumps(value, default=str) + "\n")
    sys.stdout.flush()


def error_name(error):
    # mirror assertRaises semantics: subclasses report as their base
    if isinstance(error, ValueError):
        return "ValueError"
    return type(error).__name__


def open_db(path):
    return shadow.database(Path(path))


def do_insert_records(db, rows):
    db.executemany("INSERT INTO records VALUES (?, ?, ?, ?, ?)",
                   [shadow.parse_record(row) for row in rows])
    db.commit()


def main():
    prog = json.load(sys.stdin)
    if isinstance(prog, list):
        prog = {}
    op = prog["op"]
    try:
        if op == "consts":
            emit({"marker": shadow.MARKER, "kinds": list(shadow.KINDS)})
        elif op == "insert_records":
            db = open_db(prog["db"])
            do_insert_records(db, prog["rows"])
            db.close()
            emit({"ok": True})
        elif op == "insert_events":
            db = open_db(prog["db"])
            db.executemany("INSERT INTO events VALUES (?, ?, ?, ?, ?)",
                           [tuple(e) for e in prog["events"]])
            db.commit()
            db.close()
            emit({"ok": True})
        elif op == "update_payload":
            db = open_db(prog["db"])
            db.execute("UPDATE records SET payload=? WHERE cursor=?",
                       (shadow.parse_record(prog["row"])[-1], prog["cursor"]))
            db.commit()
            db.close()
            emit({"ok": True})
        elif op == "summarize":
            db = open_db(prog["db"])
            result = shadow.summarize(db, prog["now"])
            db.close()
            emit({"ok": True, "result": result})
        elif op == "count":
            db = open_db(prog["db"])
            n = db.execute("SELECT count(*) FROM records").fetchone()[0]
            db.close()
            emit({"ok": True, "count": n})
        elif op == "parse_record":
            try:
                shadow.parse_record(prog["row"])
                emit({"ok": True})
            except (ValueError, KeyError, TypeError) as error:
                emit({"ok": False, "error": error_name(error),
                      "message": str(error)})
        elif op == "parse_compare":
            a = shadow.parse_record(prog["row_a"])
            b = shadow.parse_record(prog["row_b"])
            emit({"ok": True, "equal": list(a) == list(b)})
        elif op == "timestamp":
            try:
                emit({"ok": True, "value": shadow.timestamp(prog["s"])})
            except (ValueError, KeyError, TypeError) as error:
                emit({"ok": False, "error": error_name(error)})
        elif op == "database":
            try:
                db = shadow.database(Path(prog["path"]))
                db.close()
                emit({"ok": True})
            except (ValueError, OSError) as error:
                emit({"ok": False, "error": error_name(error),
                      "message": str(error)})
        elif op == "collect_sequence":
            db = open_db(prog["db"])
            real_run = shadow.subprocess.run
            pending = list(prog["steps"])

            def fake_run(argv, **kwargs):
                step = pending.pop(0)
                if step.get("write"):
                    kwargs["stdout"].write(step["write"].encode())
                code = step.get("code", 0)
                err = step.get("stderr", "")
                if step.get("raise_called_process"):
                    raise subprocess.CalledProcessError(code, argv, stderr=err.encode())
                return subprocess.CompletedProcess(argv, code, stderr=err.encode())

            outcomes = []
            shadow.subprocess.run = fake_run
            try:
                for _ in prog["steps"]:
                    try:
                        outcomes.append({"result": shadow.collect(db)})
                    except Exception as error:
                        outcomes.append({"error": error_name(error),
                                         "message": str(error)})
            finally:
                shadow.subprocess.run = real_run
            n = db.execute("SELECT count(*) FROM records").fetchone()[0]
            db.close()
            emit({"ok": True, "outcomes": outcomes, "count": n})
        else:
            emit({"ok": False, "error": "ValueError",
                  "message": "unknown op " + op})
    except Exception as error:
        emit({"ok": False, "error": error_name(error),
              "message": str(error)})


main()
