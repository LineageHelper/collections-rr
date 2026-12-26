set -e
cd src
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
x86_64-w64-mingw32-g++ -std=c++17 -O2 -static -municode -mwindows -DUNICODE -D_UNICODE -DAPP_VERSION="\"$1\"" -DAPP_REPO='"LineageHelper/collections-rr"' main.cpp app.res -o ../CollectionScanner.exe -lgdiplus -lgdi32 -lole32 -lwinhttp -lbcrypt -ldwmapi -lshell32 -ladvapi32 -s
rm app.res
cd ..
echo "$1 $(sha256sum CollectionScanner.exe | cut -d' ' -f1)" > version.txt
