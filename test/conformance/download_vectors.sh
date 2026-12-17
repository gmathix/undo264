#!/bin/bash


# Download official ITU-T conformance vectors
#
# AVCv1 and FRExt hold one zip per bitstream, which is unpacked into a subdirectory of its own holding the
# bitstream and the reference yuv next to it. MVC is flat: the bitstreams sit directly in MVC/ and the package
# has no reference at all (conformance_test.sh decodes them with ffmpeg, which only gives the base view).


cd "$(dirname "${BASH_SOURCE[0]}")" || exit 1

ITU_DIR="https://www.itu.int/wftp3/public/t/testsignal/SpeVideo/H264-1/v2016_02"
MANUALLY="please visit https://www.itu.int/myworkspace/t-signals/vectors?val=5 and download it manually"

# download_package <name>: downloads <name>.zip into <name>/ unless it is already there
download_package() {
    [ -d "$1" ] && return 0
    wget "$ITU_DIR/ITU-T_H.264.1(2016-02)_$1_bitstreams.zip" -O "$1.zip" \
        || { echo "$1 download failed, $MANUALLY"; exit 1; }
    unzip "$1.zip" 1> /dev/null
    rm "$1.zip"
    return 1   # it was just downloaded, so it still has to be decompressed
}

# parse a directory and unzip each bitstream archive into a subdirectory of its own
unzip_subdirs() {
  while read -r; do
    name=$(echo $REPLY | cut -d"." -f 1)
    extension=$(echo $REPLY | rev | cut -d"." -f 1 | rev)
    if [ "$extension" = "zip" ]; then
      mkdir "$1/$name"
      unzip "$1/$REPLY" -d "$1/$name" 1> /dev/null
      rm "$1/$REPLY"
    fi
  done <<< "$(ls $1)"
}

# remove encoding tracefiles which are huge
remove_tracefiles() {
  while read -r; do
    trace=$(find . -d -iname "*trace*.txt" -o -iname "*.trc" -o -iname "*.log" )
    rm -f $trace
  done <<< "$(ls $1)"
}


if ! download_package AVCv1; then
    echo "Decompressing AVCv1..."
    unzip_subdirs AVCv1
    remove_tracefiles AVCv1
fi

if ! download_package FRExt; then
    echo "Decompressing FRExt..."
    unzip_subdirs FRExt
    remove_tracefiles FRExt
fi

# MVC: the zip holds the bitstreams themselves, there is nothing else to unpack
download_package MVC
