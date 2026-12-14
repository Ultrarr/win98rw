@echo off
rem Builds w98link.exe with the C# compiler of .NET Framework 4, which
rem every Windows from 7 on has: nothing to install (docs/W98LINK.md).
set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
"%CSC%" /nologo /optimize /out:"%~dp0w98link.exe" /r:System.Drawing.dll "%~dp0w98link.cs"
