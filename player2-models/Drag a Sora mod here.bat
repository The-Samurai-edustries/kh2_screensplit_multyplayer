@echo off
where py >nul 2>nul && (py -3 "%~dp0make_p2_mod.py" %*) || (echo This needs Python 3. Get it from https://www.python.org/downloads/ if you do not have it yet.)
pause
