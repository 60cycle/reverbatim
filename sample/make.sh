#!/bin/bash
# make.sh [<the song of the vocal>]: makes piano.flac, drums.flac and vocal.flac anew from their recordings (README.md). Needs curl and ffmpeg.
# Mono, 48 kHz. Every sound is damped, so that what rings on is the reverb
set -euo pipefail
export LC_ALL=C
song=${1:+$(realpath "$1")}
if [ -n "$song" ]; then echo "1b75a43607f52270187057bba2193b7a97f8334e4756f56ac403d3f618ced8a3  $song" | sha256sum -c --quiet; fi
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flac=(-ar 48000 -ac 1 -sample_fmt s16 -compression_level 12 -map_metadata -1 -fflags +bitexact -flags:a +bitexact)

vcsl=https://raw.githubusercontent.com/sgossner/VCSL/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e
piano=Chordophones/Zithers/Upright%20Piano%2C%20Knight/Sustains/Player_vl2_rr1
hat=Idiophones/Struck%20Idiophones/Hi-Hat%20Cymbal
kick=Membranophones/Struck%20Membranophones/Bass%20Drum%201
snare=Membranophones/Struck%20Membranophones/Snare%20Drum%2C%20Modern%203

# loop <name>: 8 beats at 80 a minute, from a score with in each line
# the recording, its place in ms, semitones to tune it by, ms to skip at its start, gain in dB, ms until it is damped
loop()
{
	local in=() chain="" mix="" n=0 path at tune skip gain hold file
	while read -r path at tune skip gain hold; do
		file=$tmp/$(basename "$path").wav
		[ -f "$file" ] || curl -sfL "$vcsl/$path.wav" -o "$file"
		in+=(-i "$file")
		chain+="[$n]pan=mono|c0=.5*c0+.5*c1,asetrate=$(awk "BEGIN { printf \"%.0f\", 44100 * 2 ^ ($tune / 12) }"),aresample=48000:filter_size=64,"
		chain+="atrim=start=${skip}ms,asetpts=PTS-STARTPTS,highpass=f=45,volume=${gain}dB,"
		chain+="afade=t=out:curve=exp:st=${hold}ms:d=350ms,atrim=end=$((hold + 350))ms,adelay=$at[a$n];"
		mix+="[a$n]"
		n=$((n + 1))
	done
	ffmpeg -nostdin -v error -y "${in[@]}" -filter_complex \
		"$chain${mix}amix=inputs=$n:normalize=0:duration=longest,apad=whole_len=288000,atrim=end_sample=288000,afade=t=out:st=5980ms:d=20ms" "${flac[@]}" "$1.flac"
}

loop piano << END
${piano}_D%232    0 -1 7.3 -10.5 450
${piano}_F2       8  0 6.2  -3.4 450
${piano}_A2      16  0 5.4  -2.3 450
${piano}_C%233   24 -1 2.0  -2.9 450
${piano}_F3      32 -1 3.1  -7.2 450
${piano}_A3    1125  0 3.0  -3.0 300
${piano}_G1    1500  0 8.5  -6.6 450
${piano}_F2    1508  0 6.2  -3.4 450
${piano}_A2    1516  0 5.4  -2.3 450
${piano}_B2    1524  0 5.6  -7.7 450
${piano}_F3    1532 -1 3.1  -7.2 450
${piano}_F4    2625 -1 2.7   5.9 280
${piano}_C%232 3000 -1 7.9  -7.1 550
${piano}_F2    3008 -1 6.2  -3.4 550
${piano}_G2    3016  0 5.8  -6.0 550
${piano}_B2    3024  0 5.6  -7.7 550
${piano}_D%233 3032 -1 2.0  -2.0 550
${piano}_D%234 4125 -1 3.6   2.8 280
${piano}_C%234 4500 -1 2.8   1.8 280
${piano}_G3    4875  0 3.9  -3.8 280
${piano}_F2    5250 -1 6.2  -3.4 200
${piano}_G2    5258  0 5.8  -6.0 200
${piano}_B2    5266  0 5.6  -7.7 200
${piano}_D%233 5274 -1 2.0  -2.0 200
END

loop drums << END
$kick/BDrumNew_hit_v5_rr1_Sum     0 0 0.0  3.4 130
$hat/HiHat_HitC_v3_rr1_Mid        0 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid      375 0 5.3  3.5 120
$snare/Snare4_HitSN_v4_rr1_Mid  750 0 5.5 16.2 400
$hat/HiHat_HitC_v3_rr1_Mid      750 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid     1125 0 5.3  3.5 120
$kick/BDrumNew_hit_v5_rr1_Sum  1500 0 0.0  3.4 130
$hat/HiHat_HitC_v3_rr1_Mid     1500 0 5.3  3.5 120
$kick/BDrumNew_hit_v5_rr1_Sum  1875 0 0.0  3.4 130
$hat/HiHat_HitC_v3_rr1_Mid     1875 0 5.3  3.5 120
$snare/Snare4_HitSN_v4_rr1_Mid 2250 0 5.5 16.2 400
$hat/HiHat_HitC_v3_rr1_Mid     2250 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid     2625 0 5.3  3.5 120
$kick/BDrumNew_hit_v5_rr1_Sum  3000 0 0.0  3.4 130
$hat/HiHat_HitC_v3_rr1_Mid     3000 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid     3375 0 5.3  3.5 120
$snare/Snare4_HitSN_v4_rr1_Mid 3750 0 5.5 16.2 400
$hat/HiHat_HitC_v3_rr1_Mid     3750 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid     4125 0 5.3  3.5 120
$kick/BDrumNew_hit_v5_rr1_Sum  4500 0 0.0  3.4 130
$hat/HiHat_HitC_v3_rr1_Mid     4500 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid     4875 0 5.3  3.5 120
$snare/Snare4_HitSN_v4_rr1_Mid 5250 0 5.5 16.2 400
$hat/HiHat_HitC_v3_rr1_Mid     5250 0 5.3  3.5 120
$hat/HiHat_HitC_v3_rr1_Mid     5625 0 5.3  3.5 120
END

# vocal: the first two lines of the song, as sung, with less of the pause after them
if [ -z "$song" ]; then echo "vocal.flac left as it is: give the song's dry FLAC to make it too (README.md)"; exit; fi
ffmpeg -nostdin -v error -y -i "$song" -filter_complex "
	[0]pan=mono|c0=c0,aresample=48000:filter_size=64,highpass=f=90,volume=8.3dB,atrim=start=2800ms:end=11340ms,asetpts=PTS-STARTPTS,
	afade=t=in:d=20ms,afade=t=out:st=8460ms:d=80ms,apad=whole_len=460800,atrim=end_sample=460800" "${flac[@]}" vocal.flac
