# uso: sh host/build.sh <carpeta src> <guion.c> <exe> [opciones]
set -e
I=/c/vitasdk/arm-vita-eabi/include
mkdir -p build-host/inc build-host/img build-host/data
[ -d build-host/inc/psp2 ] || cp -r $I/psp2 $I/psp2common $I/vita2d.h $I/curl $I/vitasdk $I/vitasdk.h build-host/inc/
[ -f build-host/advances.h ] || python host/advances.py
S=$1; G=$2; E=$3; shift 3
sed "s#\.\./src/#$(pwd -W)/$S/#" host/player_host.c > build-host/player_host.c
W="-g -O1 -w -Ihost -Ibuild-host -I$S -isystem build-host/inc -DCURL_STATICLIB -Dfopen=sim_fopen -Dmemalign(a,n)=malloc(n) $*"
O=build-host/obj_$(basename $E); rm -rf $O; mkdir -p $O
c() { gcc $W $3 -c "$1" -o $O/$2.o; }
for f in auth twitch m3u8 json task images ui log text chat_view main; do case $f in main) c $S/$f.c $f -Dmain=app_main;; *) c $S/$f.c $f;; esac; done
c $S/chat.c chat -DVT_NO_NET; c $S/pktqueue.c pktqueue
c build-host/player_host.c player_host; c host/sce_host.c sce_host; c host/zeros.c zeros; c host/http_host.c http_host; c host/vita2d_host.c vita2d_host; c $G script
gcc -g -O1 -w -Ihost -c host/plat_host.c -o $O/plat_host.o
gcc $O/*.o -o $E -lwinhttp -lpthread -lm
