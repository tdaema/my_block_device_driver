#! /bin/bash

if [ -n "`lsmod | grep "mybdd"`" ]; then
    rmmod mybdd.ko
fi

# カーネルモジュールのload
insmod mybdd.ko
# major=254 minor=0 の device を mknod 
mknod /dev/myramdisk b 254 0
# ファイルシステムの作成
mkfs -t ext2 /dev/myramdisk
# ファイルシステムのマウント
# (あるファイルシステムを別のファイルシステムに組み込み、
# 1つのファイルシステムとして扱うこと)
mount -t ext2 /dev/myramdisk "`pwd`/data"

