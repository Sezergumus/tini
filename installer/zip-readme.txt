tini - guitar amp and pedal board (Windows, 64-bit)

What is in this folder
  Standalone\Tini.exe   the app: run it and pick your audio device in Settings
  VST3\Tini.vst3        the plugin (VST3): copy the whole Tini.vst3 folder to
                        C:\Program Files\Common Files\VST3
                        then rescan plugins in your DAW
  LICENSE.txt           GNU Affero General Public License v3.0

Updates
  The setup program on the download page installs both files for you, and the
  Update button in the app uses it too. To stay with the zip, replace the files
  by hand and turn off "Check for updates" in Settings.

Getting started
  tini ships without amp models. Download .nam captures and cabinet IRs
  (for example from https://www.tone3000.com) and drop them on the window:
  they are filed into the Library (Documents\tini).
  A guitar cabinet is built in until you load an IR of your own.

Low latency
  Use an ASIO driver (your audio interface's own, or FlexASIO / ASIO4ALL)
  and a buffer of 256 samples or less.

Windows SmartScreen
  The download is not code-signed. If Windows says "Windows protected your PC",
  click "More info", then "Run anyway".

Source code, issues and third-party licences:
  https://github.com/Sezergumus/tini
