@echo off
rem Build the headless Office -> PDF bridge (.NET Framework 4.6.2 + Syncfusion).
rem Output: office-bridge\bin (picked up by pack-portable.ps1 as OfficeBridge\).
setlocal
set "ROOT=%~dp0.."
dotnet build "%ROOT%\office-bridge\SpringQuickLook.OfficeBridge.csproj" -c Release ^
    -p:SolutionDir=%ROOT%\..\ -p:PreBuildEvent= ^
    -p:GenerateResourceUsePreserializedResources=true ^
    "-p:WindowsKitsRoot=E:\Windows Kits\10\" --nologo -v q
exit /b %ERRORLEVEL%