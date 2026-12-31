#!/bin/bash
# Puts the Windows installer together (run on Linux; needs nsis, python3, x86_64-w64-mingw32-strip).
# (and python3's fonttools, brotli and pillow for the window's font and icon)
#   make_installer.sh <version> <parts folder> <out.exe>
# The parts folder holds: py/ (Windows Python 3.12), wh/ (numpy, pillow, dnfile, dncil, pefile wheels),
# fonts/ (jersey-10 and jersey-15 .woff2 from @fontsource, and pick.png: Twemoji's 26cf.svg at 256 x 256), node.exe, ffmpeg.exe, node_modules/ (the xnb package), and gcc/ (powerpc-eabi GCC and binutils
# built for Windows). The Wii headers and libraries come from the devkitPro install.
set -e
V=$1 PARTS=$(realpath "$2") OUT=$(realpath -m "$3") HERE=$(dirname "$(realpath "$0")")
DKP=${DEVKITPRO:-/opt/devkitpro}; PPC=$DKP/devkitPPC; GL=$(ls -d $PPC/lib/gcc/powerpc-eabi/*/)
W=$(mktemp -d); P=$W/payload; mkdir -p $P/{bin,project,python,toolchain}
cp $PARTS/node.exe $PARTS/ffmpeg.exe $P/bin/
# the project, only what git has (never anything made from the game)
git -C $HERE/.. ls-files -z -- setup.py meta.xml source tools | (cd $HERE/.. && xargs -0 cp --parents -t $P/project)
cp -r $PARTS/node_modules $P/project/tools/
# Python, without what setup doesn't use
cp $PARTS/py/{python.exe,python3.dll,python312.dll,vcruntime140.dll,vcruntime140_1.dll,msvcp140.dll,LICENSE_PYTHON.txt} $P/python/
cp -r $PARTS/py/DLLs $PARTS/py/Lib $P/python/
cp $PARTS/py/Library/bin/{ffi-8,libbz2,libexpat,liblzma,zlib}.dll $P/python/
rm -rf $P/python/DLLs/{_ssl,_sqlite3,_tkinter,_test*,_ctypes_test}* $P/python/DLLs/*.{ico,pdb}
rm -rf $P/python/Lib/{test,idlelib,tkinter,lib2to3,ensurepip,turtledemo,distutils,pydoc_data,site-packages}
mkdir -p $P/python/Lib/site-packages
for w in $PARTS/wh/*.whl; do python3 -m zipfile -e $w $P/python/Lib/site-packages; done
rm -rf $P/python/Lib/site-packages/numpy/{*/tests,tests,_core/include,f2py,typing,random/lib} $P/python/Lib/site-packages/numpy/_core/lib
find $P/python -name __pycache__ -prune -exec rm -rf {} +; find $P/python -name '*.pdb' -delete -o -name '*.lib' -delete -o -name '*.pyi' -delete
# the compiler, and the Wii's headers and libraries
cp -r $PARTS/gcc/. $P/toolchain/
mkdir -p $P/toolchain/wii/{include,lib}
cp -r $PPC/powerpc-eabi/include/. $DKP/libogc/include/. $P/toolchain/wii/include/
rm -rf $P/toolchain/wii/include/c++
cp $DKP/libogc/lib/wii/lib{fat,wiiuse,bte,asnd,mad,ogc}.a $PPC/powerpc-eabi/lib/lib{c,m,sysbase}.a \
   $PPC/powerpc-eabi/lib/{crtmain.o,rvl.ld,libogc_common.ld} $GL/{ecrti,crtbegin,crtend,ecrtn}.o $GL/libgcc.a $P/toolchain/wii/lib/
cp $HERE/LICENSES.txt $P/
if find $P/project -name '*_gen.c' -o -name '*.pak' -o -name '*.xnb' -o -name '*.dol' -o -iname 'terraria*' | grep .; then
	echo "game files in the payload!"; exit 1; fi
du -sh $P/*; cp $HERE/installer.nsi $HERE/gui.{c,rc,manifest} $W/
python3 $HERE/make_gui.py $PARTS/fonts $W
cd $W
x86_64-w64-mingw32-windres gui.rc -o gui_rc.o
x86_64-w64-mingw32-gcc -O2 -Wall -municode -mwindows -static -s gui.c gui_rc.o -o gui.exe -lgdi32 -lole32 -lshell32 -luuid -ladvapi32 -lwindowscodecs -lmsimg32
makensis -V2 -DVERSION=$V -DOUT="$OUT" installer.nsi
ls -la "$OUT"; [ -n "$KEEP" ] && echo "kept $W" || rm -rf $W
