#!/vendor/bin/sh
# Loads LG's drivers for the antenna socket: Si2178B tuner and the chip's own demodulator, DVB-T, Australia. Then /dev/dvb*.frontend0
# is there for tv/. Off by default, androidboot.o20n.tuner=1 starts it. The demodulator part of the kernel must be on, too:
# lg1k.kdrv_skip=HDMI20_Init, or lg1k.kdrv_skip=none with HDMI.
# webOS does the same with its program for TV channels, and this is what it writes for Australia:
MODEL=TUNER_TDJM_G305D                          # DVB-T/T2/C, one tuner, no satellite
TYPE='tuner=PAL_SI2178B#0@1 demod=DVB_DTV_SOC#0@7'   # name # number of the tuner @ i2c bus
COUNTRY='country=RMM_COUNTRY_CODE_AU,group=RMM_GROUP_CODE_AJ'
PINS='\012\000\000\000\031\000\000\000\015\000\000\000'   # reset pins of tuner 1, 2 and 3: 10, 25, 13

M=${M:-/vendor/lib/modules}; F=/sys/devices/platform/wfm/frontend
say() { log -t o20n-tuner "$*"; }
fail() { say "FAILED: $*"; exit 1; }
K=/sys/module/lg1k/parameters/kdrv_skip   # not there in the emulator
skip=; [ -e $K ] && { skip=$(cat $K) || fail "can't read $K"; }
case ,$skip, in *,DEMOD_Init,*) fail "the kernel left the demodulator out, lg1k.kdrv_skip=$skip";; esac
[ -e $F ] && fail "already loaded"
load() { insmod $M/$1.ko $2 $3 || fail "$1.ko"; }
load dvb_common_adapter
load dvb_silab_adapter
# webos_tv would load the others by calling into the kernel at an address it is given. They are all loaded here instead,
# so it gets a folder without files: it looks for them, goes on and never uses the address
load webos_tv module_path=/none init_module_addr=1
load demod_khal
load dvb_dtv_soc_chip
load dvb_dtv_soc
load dvb_si2178b_chip
load si2178b
put() { printf "$2" > $F/$1 || fail "$1"; }
put tuner_nr 1
put tuner_gpio_table "$PINS"
put tuner_model_name "$MODEL\n"
put set_country "$COUNTRY"
put frontend_type "$TYPE"
n=0; until ls /dev/dvb*.frontend0 > /dev/null 2>&1; do n=$((n + 1)); [ $n -gt 20 ] && fail "no frontend"; sleep 0.2; done
say "ready: $(ls /dev/dvb*.frontend0)"
