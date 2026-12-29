# Runtime

See [C modules](c-modules.md) for source locations and ownership diagrams.

tam-atom runs the main loop. Each selected output gets a layer
surface with keyboard interactivity off and a default 34-logical-pixel
reservation. Layout refresh reconciles output selection and visibility
and keeps the last valid layout after an invalid edit. A change of edge
alone moves the open bars in place, so windows make room once. Meta+left
drag is drawn by tam-pane, which reports the edge as `layer.move`; the
session then asks the dock to move.

Workspace controls use one bounded asynchronous tag snapshot for all
outputs. A click names its output in the tag dispatch. Indicators share
helper state across outputs, while each bar owns its hover and reveal
state. Probes run only for widgets in use, and a popup holds the bar
layout stable while it owns the pointer.

A blank bar press opens a grabbing xdg popup anchored to that output.
The preview control socket accepts route toggles from the same user
and is scoped to the Wayland display. Shortcut clients use tam-pane IPC
to identify the focused output or, for Start, the pointer output.
Shortcut menus render in an ARGB layer with exclusive
keyboard focus and no work-area reservation. Escape, selection, and an
outside press on that output dismiss the menu. Layout and output changes
close the transient before disposing of the bar.
The same listener accepts select and input JSON requests for the preview.
It acknowledges prompt creation and records completion separately in
the caller's result files. Catalog reloads do not rebuild prompt rows.

The libtam JSON reader loads bounded configuration, the installed menu
catalog and user menu overrides. The periodic refresh publishes a validated merged
catalog and keeps the last valid one on read or validation failure.
libtam runs guard and provider queries with deadlines and output caps
while tam-atom continues handling input. Catalog changes discard jobs
and results from the previous version. GIO discovers desktop entries. Application
launches go through tam-app and gio launch, so they need no GTK; terminal
programs go through tam-launch-terminal. Catalog actions keep the
product's shell action format and run in the graphical application slice.
