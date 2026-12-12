@echo off
rem Builds coil on Windows: runs setup.sh with the Bash of Git for Windows.
setlocal EnableExtensions DisableDelayedExpansion

set "GIT="
for /f "delims=" %%G in ('where git 2^>nul') do if not defined GIT set "GIT=%%~dpG"
if not defined GIT (
    echo setup: error: Git for Windows is not installed. Get it with: winget install Git.Git 1>&2
    exit /b 1
)
rem git.exe is in Git\cmd, Git\bin or Git\mingw64\bin.
set "GITBASH="
for %%D in ("%GIT%..\bin\bash.exe" "%GIT%..\..\bin\bash.exe") do if not defined GITBASH if exist "%%~fD" set "GITBASH=%%~fD"
if not defined GITBASH (
    echo setup: error: cannot find Git's bash.exe near "%GIT%" 1>&2
    exit /b 1
)
"%GITBASH%" --login "%~dp0setup.sh" %*
exit /b %ERRORLEVEL%
