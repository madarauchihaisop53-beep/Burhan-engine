@echo off
rem BURHAN Engine Gradle launcher for Windows. Mirrors the shell script logic:
rem use the official wrapper when its JAR is present, otherwise fetch the pinned distribution.
setlocal enabledelayedexpansion

set APP_HOME=%~dp0
if exist "%APP_HOME%gradle\wrapper\gradle-wrapper.jar" (
  if defined JAVA_HOME (
    "%JAVA_HOME%\bin\java" -classpath "%APP_HOME%gradle\wrapper\gradle-wrapper.jar" org.gradle.wrapper.GradleWrapperMain %*
  ) else (
    java -classpath "%APP_HOME%gradle\wrapper\gradle-wrapper.jar" org.gradle.wrapper.GradleWrapperMain %*
  )
  exit /b %ERRORLEVEL%
)

for /f "tokens=1,* delims==" %%A in ('findstr /b "distributionUrl=" "%APP_HOME%gradle\wrapper\gradle-wrapper.properties"') do set DIST_URL=%%B
set DIST_URL=%DIST_URL:\:=:%
for %%F in ("%DIST_URL%") do set ARCHIVE_NAME=%%~nxF
set VERSION=%ARCHIVE_NAME:-bin.zip=%
set VERSION=%VERSION:gradle-=%

set CACHE=%USERPROFILE%\.burhan-gradle
set DIST=%CACHE%\%VERSION%
if not exist "%DIST%\bin\gradle.bat" (
  if not exist "%CACHE%" mkdir "%CACHE%"
  echo Downloading Gradle %VERSION% ...
  powershell -NoProfile -Command "Invoke-WebRequest -Uri '%DIST_URL%' -OutFile '%CACHE%\gradle.zip'"
  powershell -NoProfile -Command "Expand-Archive -Force '%CACHE%\gradle.zip' '%CACHE%'"
  del "%CACHE%\gradle.zip"
)
call "%DIST%\bin\gradle.bat" %*
endlocal
