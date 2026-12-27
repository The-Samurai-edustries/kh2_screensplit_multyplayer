@echo off
where pyw >nul 2>nul
if errorlevel 1 goto nopython
start "" pyw -3 "%~dp0start.py" %*
exit /b
:nopython
echo The Boss Picker needs Python 3. Get it from https://www.python.org/downloads/ and run this again.
pause
