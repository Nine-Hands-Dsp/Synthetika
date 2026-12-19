@echo off
rem Synthetika (NINE HANDS | DSP) - compilation locale Windows (CMake + Visual Studio 2022)
rem   build_windows.bat           compile, resultat dans dist\Synthetika.vst3
rem   build_windows.bat install   compile puis copie dans C:\Program Files\Common Files\VST3 (lancer en administrateur)
setlocal
cd /d "%~dp0"
set "HERE=%CD%"
if not "%HERE:~200,1%"=="" echo [!] Chemin tres long : rapprochez le dossier de la racine du disque (limite Windows de 260 caracteres).
rem restes d'une configuration ratee (telechargement de JUCE interrompu)
if exist "build\_deps\juce-subbuild" if not exist "build\_deps\juce-src\CMakeLists.txt" rmdir /s /q "build\_deps"
cmake -B build -G "Visual Studio 17 2022" -A x64 || goto :err
cmake --build build --config Release --target Synthetika_VST3 || goto :err
if exist dist\Synthetika.vst3 rmdir /s /q dist\Synthetika.vst3
xcopy /e /i /q /y "build\Synthetika_artefacts\Release\VST3\Synthetika.vst3" "dist\Synthetika.vst3" >nul || goto :err
echo.
echo OK : dist\Synthetika.vst3
if /i "%1"=="install" (
  xcopy /e /i /q /y "dist\Synthetika.vst3" "C:\Program Files\Common Files\VST3\Synthetika.vst3" >nul || goto :err
  echo Installe dans C:\Program Files\Common Files\VST3
)
exit /b 0
:err
echo.
echo ECHEC de la compilation (voir les messages ci-dessus).
exit /b 1
