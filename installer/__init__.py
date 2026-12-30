"""The XCX installer: builds a playable Xenoblade Chronicles X: Definitive Edition folder from the player's own
extracted game (docs/installer.md).

    python -m installer --game PATH --lang CODE --dest DIR [--root DIR] [--temp DIR]

Modules: layout (where the bundled tools are, release or repository), events (JSON progress on stdout and the log
file), state (xcx-install.json), runner (which steps run: resume and update), steps (the setup steps), ini (xcx.ini),
mod_folders (our mods' folders), cli (the command line). text/en.json holds the English text of every message id the
events carry.

Standard library only. Runs on Python 3.14.
"""
