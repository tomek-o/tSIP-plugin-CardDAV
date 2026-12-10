#!/bin/sh
# Build the harness for Windows (MinGW, 32-bit) and run it under Wine against the Radicale test server.
# Needs jsoncpp objects: compile ../tSIP/jsoncpp/src/lib_json/json_{reader,value,writer}.cpp to $OBJ first.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
TSIP=$HERE/../tSIP
OBJ=${OBJ:-/tmp}
i686-w64-mingw32-g++ -std=c++17 -Wall -Wextra -I"$HERE" -I"$TSIP/jsoncpp/include" -I"$TSIP/tSIP/phone" \
  -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601 -O0 -g "$HERE/test/test.cpp" \
  "$HERE/CardDav.cpp" "$HERE/VCard.cpp" "$HERE/Config.cpp" "$HERE/Index.cpp" "$HERE/Sync.cpp" \
  "$OBJ/json_reader.o" "$OBJ/json_value.o" "$OBJ/json_writer.o" -o "$OBJ/cardav_test.exe" -static -lwinhttp -lcrypt32 -lws2_32
WINEDEBUG=-all wine "$OBJ/cardav_test.exe"
