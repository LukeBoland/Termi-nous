# ConPTY

Microsoft's pseudoconsole, as Windows Terminal uses it: `conpty.dll` and `OpenConsole.exe`, copied next to
`Termi-nous.exe` by both builds. Local sessions use it when it is there (see `ConPtyApi` in `src/Session.cpp`), and
the older one built into Windows otherwise.

Windows' own keeps a copy of the screen, re-wraps it when the terminal is resized and paints it again, joining rows it
took as wrapped (any full-width row, such as an AI agent's input box or apt's progress bar) into bars across the
screen. This one leaves reflowing to the terminal (`Terminal::Resize`).

- Package: [Microsoft.Windows.Console.ConPTY](https://www.nuget.org/packages/Microsoft.Windows.Console.ConPTY) 1.25.261109001,
  from <https://github.com/microsoft/terminal>; `x64/conpty.dll` is `runtimes/win-x64/native/conpty.dll` and
  `x64/OpenConsole.exe` is `build/native/runtimes/x64/OpenConsole.exe`. Both are signed by Microsoft Corporation.
- Licence: MIT ([LICENSE](LICENSE)).
- SHA-256:
  - package `.nupkg`: `3d77f535df848e44225c2a8912ac844fecb23f3057732b639f3034b587496f09`
  - `x64/conpty.dll`: `e971856f89748dc3b458125e9afdd79b5e9574a7c937676116d3cbbd3b71f492`
  - `x64/OpenConsole.exe`: `b17e48b07ef153b420f0a6e178bacd31fb4c3390e21ae746586213fc0719a775`

To update, download the package from NuGet, check the signatures (`Get-AuthenticodeSignature`), copy the two files and
change the version and hashes here.
