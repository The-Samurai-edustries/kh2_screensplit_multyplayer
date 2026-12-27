@echo off
where pyw >nul 2>nul && (start "" pyw -3 "%~dp0start.py" %*) || (echo The Boss Picker needs Python 3. Get it from https://www.python.org/downloads/ and run this again. & pause)
