@echo off
rem Optional: build GLFW via CMake + Visual Studio generator (course-tutorial route).
rem Auto-detects VS via vswhere; uses the IDE-bundled CMake when present.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH set "VSPATH=C:\Program Files\Microsoft Visual Studio\18\Community"
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "CMAKE=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CMAKE%" set "CMAKE=cmake"
set ROOT=%~dp0
"%CMAKE%" -S "%ROOT%deps\glfw-3.4" -B "%ROOT%deps\glfw-build-vs" -A x64 -DGLFW_BUILD_EXAMPLES=OFF -DGLFW_BUILD_TESTS=OFF -DGLFW_BUILD_DOCS=OFF -DGLFW_INSTALL=OFF || exit /b 1
"%CMAKE%" --build "%ROOT%deps\glfw-build-vs" --config Release || exit /b 1
cd /d "%~dp0"
cl /nologo /O2 /EHsc /std:c++17 /utf-8 /DGLFW_INCLUDE_NONE /I"%ROOT%deps\glad\include" /I"%ROOT%deps\glfw-3.4\include" /I"%ROOT%deps\glm" /Isrc src\main.cpp "%ROOT%deps\glad\src\glad.c" /Febackrooms.exe /link /LIBPATH:"%ROOT%deps\glfw-build-vs\src\Release" glfw3.lib opengl32.lib user32.lib gdi32.lib shell32.lib || exit /b 1
echo BUILD_OK
