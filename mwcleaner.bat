@echo off
chcp 866
title Loading
color 0a
cls
SETLOCAL EnableDelayedExpansion
for /F "tokens=1,2 delims=#" %%a in ('"prompt #$H#$E# & echo on & for %%b in (1) do rem"') do (
set "DEL=%%a"
)
goto main

:main
Title Menu - MwCleaner
cls
call :ColorText 0a "      ______________________________________________________________________________________________________"
echo.
echo.       .___  ___. ____    __    ____  ______  __       _______     ___      .__   __.  _______ .______      
echo.       /   \/   / \   \  /  \  /   / /      //  /     /   ____/   /   \     /  \ /  / /   ____//   _  \     
echo.       /  \  /  /  \   \/    \/   / /  ,----'/  /     /  /__     /  ^  \    /   \/  / /  /__   /  /_)  /    
echo.       /  /\//  /   \            /  /  /     /  /     /   __/   /  /_\  \   /  . `  / /   __/  /      /     
echo.       /  /  /  /    \    /\    /   /  `----./  `----./  /____ /  _____  \  /  /\   / /  /____ /  /\  \----.
echo.       /__/  /__/     \__/  \__/     \______//_______//_______/__/     \__\ /__/ \__/ /_______// _/ `._____/                               
call :ColorText 0a "      ______________________________________________________________________________________________________"
echo.                     MwCleaner Copyright               License: DEMO                        Version:  0.0.2 (no-admin)
call :ColorText 0a "      ______________________________________________________________________________________________________"
echo.
echo.
call :GetFreeSpace C FREE_NOW
set /a FREE_NOW_MB=%FREE_NOW% / 1048576
echo.    Свободно на диске C: сейчас: !FREE_NOW_MB! MB
echo.
call :ColorText 0f "["
call :ColorText 0a " 1"
call :ColorText 0f " ]"
call :ColorText 07 " - "
call :ColorText 05 " Очистка текущего пользователя (с отчетом о месте) "
echo.
echo.                                                                                        [ 2 ] - FAQ
echo.                                                                                        [ 3 ] - Только показать место на диске
echo.                                                                                        [ 4 ] - Выход
echo.
set /p choose=" - "

if /i "%choose%"=="1" (goto cleaningtempfiles)
if /i "%choose%"=="2" (goto faqmenu)
if /i "%choose%"=="3" (goto diskonly)
if /i "%choose%"=="4" (exit)
goto main

:diskonly
cls
call :GetFreeSpace C FREE_X
set /a FREE_X_MB=%FREE_X% / 1048576
echo.
echo  Свободное место на диске C: !FREE_X_MB! MB
echo.
pause
goto main

:: ======================================================================
:: Подсчёт свободного места на диске (возвращает байты в переменную %2)
:: Использование: call :GetFreeSpace C RESULTVAR
:: Не требует прав администратора.
:: ======================================================================
:GetFreeSpace
set "_drv=%~1:"
for /f "usebackq tokens=1,2 delims==" %%A in (`wmic logicaldisk where "DeviceID='%_drv%'" get FreeSpace /value 2^>nul ^| find "="`) do (
    if /i "%%A"=="FreeSpace" set "%2=%%B"
)
goto :eof

:cleaningtempfiles
Title Очистка - MwCleaner
cls
echo.
echo  ===========================================================
echo   Замер места ПЕРЕД очисткой...
echo  ===========================================================
call :GetFreeSpace C FREE_BEFORE
set /a FREE_BEFORE_MB=%FREE_BEFORE% / 1048576
echo   Свободно до очистки: %FREE_BEFORE_MB% MB
echo.
echo  ===========================================================
echo   Начинаю очистку профиля текущего пользователя (без прав админа)...
echo  ===========================================================
echo.

echo  [1/9] Временные файлы пользователя (%%temp%%)...
del /s /f /q "%temp%\*.*" >nul 2>&1
for /d %%x in ("%temp%\*.*") do rd /s /q "%%x" >nul 2>&1

echo  [2/9] Кэш интернета (Internet Explorer / Edge Legacy, свой профиль)...
del /f /s /q "%userprofile%\AppData\Local\Microsoft\Windows\INetCache\*.*" >nul 2>&1

echo  [3/9] Кэш и история Google Chrome (все профили текущего пользователя)...
taskkill /f /im chrome.exe >nul 2>&1
for /d %%p in ("%userprofile%\AppData\Local\Google\Chrome\User Data\*") do (
    del /f /s /q "%%p\Cache\*.*" >nul 2>&1
    del /f /s /q "%%p\Code Cache\*.*" >nul 2>&1
    del /f /s /q "%%p\GPUCache\*.*" >nul 2>&1
    del /f /q "%%p\History" >nul 2>&1
)

echo  [4/9] Кэш Microsoft Edge (Chromium, текущий пользователь)...
taskkill /f /im msedge.exe >nul 2>&1
for /d %%p in ("%userprofile%\AppData\Local\Microsoft\Edge\User Data\*") do (
    del /f /s /q "%%p\Cache\*.*" >nul 2>&1
    del /f /s /q "%%p\Code Cache\*.*" >nul 2>&1
    del /f /s /q "%%p\GPUCache\*.*" >nul 2>&1
)

echo  [5/9] Кэш Mozilla Firefox (текущий пользователь)...
taskkill /f /im firefox.exe >nul 2>&1
for /d %%p in ("%userprofile%\AppData\Local\Mozilla\Firefox\Profiles\*") do (
    del /f /s /q "%%p\cache2\*.*" >nul 2>&1
)

echo  [6/9] Кэш миниатюр (thumbnails, текущий пользователь)...
del /f /s /q "%userprofile%\AppData\Local\Microsoft\Windows\Explorer\thumbcache_*.db" >nul 2>&1

echo  [7/9] Отчёты об ошибках Windows (WER, текущий пользователь)...
del /f /s /q "%localappdata%\Microsoft\Windows\WER\*.*" >nul 2>&1

echo  [8/9] Временные загрузки и .tmp-файлы в профиле...
del /f /s /q "%userprofile%\Downloads\*.tmp" >nul 2>&1
del /f /s /q "%userprofile%\AppData\Local\Temp\*.*" >nul 2>&1

echo  [9/9] Корзина текущего пользователя...
powershell -NoProfile -Command "Clear-RecycleBin -Force -ErrorAction SilentlyContinue" >nul 2>&1

echo.
echo  ===========================================================
echo   Очистка завершена. Замер места ПОСЛЕ очистки...
echo  ===========================================================
call :GetFreeSpace C FREE_AFTER
set /a FREE_AFTER_MB=%FREE_AFTER% / 1048576
set /a CLEANED_MB=%FREE_AFTER_MB% - %FREE_BEFORE_MB%
set /a CLEANED_GB_INT=%CLEANED_MB% / 1024

if %CLEANED_MB% LSS 0 set /a CLEANED_MB=0

cls
call :ColorText 0a "      ______________________________________________________________________________________________________"
echo.
echo.                                        ОТЧЁТ ОБ ОЧИСТКЕ ДИСКА
echo.
call :ColorText 0a "      ______________________________________________________________________________________________________"
echo.
echo.    Свободно ДО очистки:    %FREE_BEFORE_MB% MB
echo.    Свободно ПОСЛЕ очистки: %FREE_AFTER_MB% MB
echo.
echo.    ОЧИЩЕНО:                %CLEANED_MB% MB  (~%CLEANED_GB_INT% GB)
echo.
call :ColorText 0a "      ______________________________________________________________________________________________________"
echo.
echo.
pause
goto main

:faqmenu
Title FAQ - MwCleaner
cls
echo. MwCleaner - Closed of Source Project for everyone
echo. Программа для очистки временных файлов и кэшей ТЕКУЩЕГО пользователя
echo. Не требует прав администратора - чистит только то, что доступно
echo. в профиле текущего пользователя: temp, кэш браузеров, корзину,
echo. кэш миниатюр, отчёты об ошибках.
echo. Перед запуском закройте важные открытые документы и сохраните работу,
echo. т.к. браузеры будут принудительно закрыты для очистки их кэша.
echo.
echo. Thanks for read FAQ (By Owner of MwCleaner - Rxseeesh)
ping 127.0.0.1 -n 5 >nul
goto main

:ColorText
echo off
<nul set /p ".=%DEL%" > "%~2"
findstr /v /a:%1 /R "^$" "%~2" nul
del "%~2" > nul 2>&1
goto :eof
