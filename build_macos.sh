#!/bin/bash
# Synthetika (NINE HANDS | DSP) - compilation locale macOS (binaire universel), resultat dans dist/Synthetika.vst3
# ./build_macos.sh install  -> copie aussi dans ~/Library/Audio/Plug-Ins/VST3
set -e
cd "$(dirname "$0")"
cmake -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release --target Synthetika_VST3
rm -rf dist/Synthetika.vst3 && mkdir -p dist
cp -R build/Synthetika_artefacts/Release/VST3/Synthetika.vst3 dist/
codesign --force --deep -s - dist/Synthetika.vst3 || true
echo "OK : dist/Synthetika.vst3"
if [ "$1" = "install" ]; then
  mkdir -p ~/Library/Audio/Plug-Ins/VST3 && rm -rf ~/Library/Audio/Plug-Ins/VST3/Synthetika.vst3
  cp -R dist/Synthetika.vst3 ~/Library/Audio/Plug-Ins/VST3/ && echo "Installe dans ~/Library/Audio/Plug-Ins/VST3"
fi
