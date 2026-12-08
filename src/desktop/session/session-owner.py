"""Run one graphical session under the calling login's seat and VT."""
import fcntl
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

TARGET = "tam-pane-session.target"
SCOPE = "tam-pane-session.scope"
# tam-pane and the programs it starts write their messages to stderr. Through
# systemd-cat they reach the journal with a timestamp and libtam's priority
# prefixes, instead of the console behind the desktop where nothing keeps them.
JOURNAL = ("/usr/bin/systemd-cat", "--identifier=tam-pane", "--level-prefix=true", "--")
SYSTEMCTL = ("/usr/bin/systemctl", "--user")
SESSION_ENV = (
    "WAYLAND_DISPLAY", "TAM_PANE_SOCKET", "DISPLAY", "TAMLINUX_SESSION",
    "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "XDG_SESSION_TYPE",
    "XCURSOR_SIZE", "XCURSOR_THEME", "QT_QPA_PLATFORM", "GDK_BACKEND",
    "MOZ_ENABLE_WAYLAND", "ELECTRON_OZONE_PLATFORM_HINT",
    "TAMLINUX_VERSION_NOTES", "TAMLINUX_STAY_AWAKE_FILE", "TAM_PANE_BIN",
)


def clear_environment():
    commands = [
        ("/usr/bin/dbus-update-activation-environment", *(key + "=" for key in SESSION_ENV)),
        (*SYSTEMCTL, "unset-environment", *SESSION_ENV),
    ]
    for command in commands:
        subprocess.run(command, timeout=10, check=False)


def ready():
    if not all(os.environ.get(key) for key in ("WAYLAND_DISPLAY", "TAM_PANE_SOCKET")):
        raise ValueError("compositor sockets are missing")
    subprocess.run(
        ("/usr/bin/dbus-update-activation-environment", "--systemd",
         *(f"{key}={os.environ.get(key, '')}" for key in SESSION_ENV)),
        timeout=10, check=True,
    )
    # Stop the previous frontend and GTK activation before taking new requests.
    subprocess.run((*SYSTEMCTL, "stop", "xdg-desktop-portal.service",
                    "xdg-desktop-portal-gtk.service"), timeout=10, check=True)
    backend = "org.freedesktop.impl.portal.desktop.tamlinux"
    deadline = time.monotonic() + 6
    while subprocess.run(("/usr/bin/busctl", "--user", "--quiet", "status", backend),
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         timeout=2, check=False).returncode:
        if time.monotonic() >= deadline:
            print("Tamlinux: screen capture portal did not register", file=sys.stderr)
            break
        time.sleep(0.1)
    subprocess.run((*SYSTEMCTL, "start", TARGET), timeout=15, check=True)


def initialize():
    commands = Path(os.environ["TAMLINUX_BIN"])
    subprocess.run((commands / "tam-theme-init",), check=True)
    subprocess.run((commands / "tam-session-init",), check=True, stdout=subprocess.DEVNULL)
    try:
        subprocess.run((commands / "tam-macro", "sync", "--pane-only"), check=True)
    except (OSError, subprocess.CalledProcessError):
        print("Tamlinux could not refresh tam-pane macros; using existing bindings.",
              file=sys.stderr)


def run(argv):
    path = Path(os.environ["XDG_RUNTIME_DIR"]) / "tam-pane-session.lock"
    fd = os.open(path, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW | os.O_CLOEXEC, 0o600)
    with os.fdopen(fd, "w"):
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        subprocess.run((sys.executable, "-I", str(Path(__file__).with_name("wait-stopped.py"))),
                       timeout=35, check=True)
        initialize()
        child = None
        stopping = False

        def stop(_signum, _frame):
            nonlocal stopping
            stopping = True

        for signum in (signal.SIGHUP, signal.SIGTERM, signal.SIGINT):
            signal.signal(signum, stop)
        try:
            child = subprocess.Popen((
                "/usr/bin/systemd-run", "--user", "--scope", "--quiet", "--collect",
                "--slice=session.slice", f"--unit={SCOPE}",
                f"--property=PartOf={TARGET}", "--", *JOURNAL, *argv,
            ))
            deadline = time.monotonic() + 30
            active = False
            while not stopping and child.poll() is None:
                if not active:
                    active = subprocess.run((*SYSTEMCTL, "is-active", "--quiet", TARGET),
                                            timeout=3, check=False).returncode == 0
                    if not active and time.monotonic() >= deadline:
                        raise TimeoutError("graphical session did not become ready")
                time.sleep(0.2 if not active else 0.5)
            return child.returncode or 0
        finally:
            if child is not None:
                try:
                    subprocess.run((*SYSTEMCTL, "stop", TARGET), timeout=20, check=True)
                    if child.poll() is None:
                        subprocess.run((*SYSTEMCTL, "stop", SCOPE), timeout=10, check=False)
                    child.wait(timeout=5)
                finally:
                    clear_environment()


if __name__ == "__main__":
    try:
        if sys.argv[1:] == ["ready"]:
            ready()
        elif len(sys.argv) > 2 and sys.argv[1] == "run":
            sys.exit(run(sys.argv[2:]))
        else:
            raise ValueError("expected ready or run COMMAND")
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        sys.exit(f"Tamlinux session: {error}")
