@echo off
rem Build GLFW + GLAD + main with MSVC directly (no CMake needed).
rem Auto-detects Visual Studio via vswhere; requires VS2017+ with C++ workload.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH set "VSPATH=C:\Program Files\Microsoft Visual Studio\18\Community"
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set ROOT=%~dp0
cd /d "%~dp0"
if not exist obj mkdir obj
if not exist glfw3.lib (
  cl /nologo /c /O2 /D_GLFW_WIN32 /I"%ROOT%deps\glfw-3.4\include" /I"%ROOT%deps\glfw-3.4\src" /Foobj\ ^
    "%ROOT%deps\glfw-3.4\src\context.c" "%ROOT%deps\glfw-3.4\src\init.c" "%ROOT%deps\glfw-3.4\src\input.c" ^
    "%ROOT%deps\glfw-3.4\src\monitor.c" "%ROOT%deps\glfw-3.4\src\platform.c" "%ROOT%deps\glfw-3.4\src\vulkan.c" ^
    "%ROOT%deps\glfw-3.4\src\window.c" "%ROOT%deps\glfw-3.4\src\egl_context.c" "%ROOT%deps\glfw-3.4\src\osmesa_context.c" ^
    "%ROOT%deps\glfw-3.4\src\null_init.c" "%ROOT%deps\glfw-3.4\src\null_joystick.c" "%ROOT%deps\glfw-3.4\src\null_monitor.c" ^
    "%ROOT%deps\glfw-3.4\src\null_window.c" "%ROOT%deps\glfw-3.4\src\win32_init.c" "%ROOT%deps\glfw-3.4\src\win32_joystick.c" ^
    "%ROOT%deps\glfw-3.4\src\win32_module.c" "%ROOT%deps\glfw-3.4\src\win32_monitor.c" "%ROOT%deps\glfw-3.4\src\win32_thread.c" ^
    "%ROOT%deps\glfw-3.4\src\win32_time.c" "%ROOT%deps\glfw-3.4\src\win32_window.c" "%ROOT%deps\glfw-3.4\src\wgl_context.c" || exit /b 1
  lib /nologo /OUT:glfw3.lib obj\*.obj || exit /b 1
)
cl /nologo /c /O2 /I"%ROOT%deps\glad\include" /Foobj\glad.obj "%ROOT%deps\glad\src\glad.c" || exit /b 1
cl /nologo /O2 /EHsc /std:c++17 /utf-8 /DGLFW_INCLUDE_NONE /I"%ROOT%deps\glad\include" /I"%ROOT%deps\glfw-3.4\include" /I"%ROOT%deps\glm" /Isrc src\main.cpp obj\glad.obj /Febackrooms.exe /link glfw3.lib opengl32.lib user32.lib gdi32.lib shell32.lib || exit /b 1
echo BUILD_OK
