@echo off
rem Fetches Coil's vendored toolchain sources (Windows).
rem Linux, macOS and WSL: setup.sh. Keep the two in step.
rem
rem   vendor\setup.bat          fetch the pinned commit, or update to it
rem   vendor\setup.bat --force  same, discarding local edits under vendor\llvm
rem
rem Sources are fetched at the commit in <name>.pin only, without history, and
rem checked out sparsely (see <name>.sparse). Safe to run again at any time.
rem setup.sh says why these are not git submodules.
setlocal EnableExtensions DisableDelayedExpansion

set "FORCE="
if "%~1"=="" goto args_ok
if /i "%~1"=="--force" (
    set "FORCE=--force"
    goto args_ok
)
echo setup: error: unknown argument '%~1' (usage: vendor\setup.bat [--force]) 1>&2
exit /b 1

:args_ok
pushd "%~dp0.." || exit /b 1
where git >nul 2>nul || (
    echo setup: error: git is not installed 1>&2
    goto fail
)

call :fetch_source llvm || goto fail

set "MISSING="
for %%T in (cmake ninja python) do (
    where %%T >nul 2>nul || call set "MISSING=%%MISSING%% %%T"
)
if defined MISSING (
    echo setup: to build LLVM, also install:%MISSING%
    echo setup:   e.g. winget install Kitware.CMake Ninja-build.Ninja Python.Python.3.13
)
echo setup: done
popd
exit /b 0

:fail
popd
exit /b 1

rem fetch_source <name>: vendor/<name>, limited to vendor/<name>.sparse.
:fetch_source
set "SRC=vendor/%~1"
set "SPARSE=%CD%\vendor\%~1.sparse"
set "URL="
set "TAG="
set "PIN="
for /f "usebackq eol=# tokens=1,* delims==" %%A in ("vendor\%~1.pin") do (
    if "%%A"=="url" set "URL=%%B"
    if "%%A"=="tag" set "TAG=%%B"
    if "%%A"=="commit" set "PIN=%%B"
)
if not defined URL goto bad_pin
if not defined TAG goto bad_pin
if not defined PIN goto bad_pin

if exist "%SRC%/.git" goto have_repo
git init -q --object-format=sha1 "%SRC%" || exit /b 1
git -C "%SRC%" remote add origin "%URL%" || exit /b 1
goto configure

:have_repo
git -C "%SRC%" remote set-url origin "%URL%" || exit /b 1
if defined FORCE goto configure
git -C "%SRC%" rev-parse -q --verify HEAD >nul 2>nul || goto configure
set "DIRTY="
for /f "delims=" %%S in ('git -C "%SRC%" status --porcelain --untracked-files^=no') do set "DIRTY=1"
if defined DIRTY (
    echo setup: error: %SRC% has local edits; put them in vendor/patches/%~1, or use --force to discard them 1>&2
    exit /b 1
)

:configure
rem The sources are LF everywhere, and some paths are long for Windows.
git -C "%SRC%" config core.autocrlf false || exit /b 1
git -C "%SRC%" config core.longpaths true || exit /b 1

git -C "%SRC%" cat-file -e "%PIN%^{commit}" 2>nul && goto fetched
echo setup: fetching %SRC%: %TAG% (%PIN:~0,12%)
git -C "%SRC%" fetch --depth 1 --filter=blob:none --no-tags origin %PIN% || exit /b 1

:fetched
findstr /v /b "#" "%SPARSE%" | git -C "%SRC%" sparse-checkout set --no-cone --stdin || exit /b 1
echo setup: checking out %SRC%
git -C "%SRC%" checkout -q %FORCE% --detach %PIN% || exit /b 1
echo setup: %SRC% is at %TAG% (%PIN:~0,12%)
exit /b 0

:bad_pin
echo setup: error: vendor/%~1.pin needs url, tag and commit 1>&2
exit /b 1
