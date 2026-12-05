@echo off
rem SPDX-License-Identifier: AGPL-3.0-or-later
rem Runs PlatformIO from a local tools folder (.tools\pio-py, not in git), for a
rem computer without PlatformIO installed. With PlatformIO installed, use pio.
rem   pio.cmd run              build
rem   pio.cmd run -t upload    build and send to the board over USB
rem   pio.cmd device monitor   read what the board prints
set PYTHONPATH=%~dp0..\.tools\pio-py
python -m platformio %*
