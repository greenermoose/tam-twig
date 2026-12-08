# Code taken from other projects

This file lists every piece of code tam-idol takes from another project.
An idea taken without its code goes in `ideas/`, not here.

## Session files and commands from tam-stem (D303)

- **Project:** tam-stem (Tamlinux), moved here on 2026-12-08
- **License:** GPL-3.0, as this repository
- **What:** `src/desktop/` (session, shell host, menu, plugins, capture
  portal, protocol-shadow, session user units) and the session commands
  under `src/commands/`. Ported pieces keep their inline attribution and
  license files, including `src/desktop/menu/LICENSE-omarchy`.

## How to record a piece

One section per piece, newest last:

    ## <what it is>

    - **Project:** name and URL
    - **License:** the project's license
    - **Source:** file path in the project, and the commit it came from
    - **Here:** the file or files it now lives in
    - **Changes:** how it was rewritten or reshaped, and why
    - **Taken:** YYYY-MM-DD

Add the project's copyright notice to `COPYRIGHT` in the same commit.
When upstream fixes a bug in code we took, check whether our copy has
the same bug, and record what we did in `bugs/`.
