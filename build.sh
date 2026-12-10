#!/bin/sh
# Build tSIP CardDAV plugin (CardDAV.dll) on Linux with the 32-bit MinGW cross compiler.
# Same result as build.bat (Windows, Code::Blocks MinGW), same flags as the Makefile.
#
# Usage: ./build.sh [release|debug|clean]
#   default: release -> bin/Release/CardDAV.dll
#
# Environment:
#   CROSS      cross prefix, default i686-w64-mingw32
#   TSIP_DIR   tSIP application directory; if it has Debug_Build / Release_Build,
#              the DLL is copied to <dir>/<build>/phone (like copy_to_tsip.bat)

set -e
cd "$(dirname "$0")"

CROSS=${CROSS:-i686-w64-mingw32}
CXX=$CROSS-g++
WINDRES=$CROSS-windres
OBJDUMP=$CROSS-objdump

TSIP_ROOT=../tSIP
TSIP_PHONE_DIR=$TSIP_ROOT/tSIP/phone
JSONCPP_DIR=$TSIP_ROOT/jsoncpp

CONFIG=${1:-release}
case "$CONFIG" in
	clean)
		rm -rf bin obj
		echo "cleaned"
		exit 0 ;;
	release)
		OUTDIR=bin/Release; OBJDIR=obj/Release; OPT="-Os"; LDSTRIP="-s" ;;
	debug)
		OUTDIR=bin/Debug; OBJDIR=obj/Debug; OPT="-g"; LDSTRIP="" ;;
	*)
		echo "ERROR: unknown configuration \"$CONFIG\", use release, debug or clean" >&2
		exit 1 ;;
esac

if ! command -v "$CXX" >/dev/null 2>&1; then
	echo "ERROR: $CXX not found - install the MinGW-w64 32-bit toolchain (e.g. apt install g++-mingw-w64-i686)" >&2
	exit 1
fi

CXXFLAGS="-std=c++17 -Wall -Wextra -I$JSONCPP_DIR/include -I$TSIP_PHONE_DIR -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601 $OPT"
LDFLAGS="-shared -static -Wl,--add-stdcall-alias $LDSTRIP"
LIBS="-lwinhttp -lcrypt32 -lcomctl32 -lgdi32 -luser32 -lshell32"

SOURCES="main.cpp Config.cpp VCard.cpp CardDav.cpp Index.cpp Sync.cpp Page.cpp SettingsDialog.cpp ContactDialog.cpp"
JSON_SOURCES="json_reader json_value json_writer"

mkdir -p "$OUTDIR" "$OBJDIR/$JSONCPP_DIR/src/lib_json"

echo "Building $CONFIG ..."
OBJECTS=""
for s in $SOURCES; do
	o="$OBJDIR/${s%.cpp}.o"
	"$CXX" $CXXFLAGS -MMD -MP -c "$s" -o "$o"
	OBJECTS="$OBJECTS $o"
done
for j in $JSON_SOURCES; do
	o="$OBJDIR/$j.o"
	"$CXX" $CXXFLAGS -Wno-unused-parameter -c "$JSONCPP_DIR/src/lib_json/$j.cpp" -o "$o"
	OBJECTS="$OBJECTS $o"
done
"$WINDRES" -O coff version.rc -o "$OBJDIR/version.o"

TARGET="$OUTDIR/CardDAV.dll"
"$CXX" $LDFLAGS -o "$TARGET" $OBJECTS "$OBJDIR/version.o" $LIBS

echo
echo "Exports (tSipPluginInit expected):"
if ! "$OBJDUMP" -p "$TARGET" | grep -q "tSipPluginInit"; then
	echo "ERROR: tSipPluginInit export not found" >&2
	exit 1
fi
"$OBJDUMP" -p "$TARGET" | grep "tSipPluginInit"

echo
echo "Imported DLLs (no MinGW runtime DLL expected):"
"$OBJDUMP" -p "$TARGET" | grep "DLL Name"
if "$OBJDUMP" -p "$TARGET" | grep -qi "libstdc++\|libgcc_s\|libwinpthread"; then
	echo "ERROR: depends on MinGW runtime DLL - check static linking" >&2
	exit 1
fi

if [ -n "$TSIP_DIR" ]; then
	for b in Debug_Build Release_Build; do
		if [ -d "$TSIP_DIR/$b" ]; then
			mkdir -p "$TSIP_DIR/$b/phone"
			cp -f "$TARGET" "$TSIP_DIR/$b/phone/" && echo "Updated $TSIP_DIR/$b/phone/CardDAV.dll"
		else
			echo "Skipped $TSIP_DIR/$b - directory not found"
		fi
	done
fi

echo
echo "OK: $TARGET ($(wc -c < "$TARGET") bytes)"
