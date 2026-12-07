cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(esp32s3_usb_mic)

# ---------------------------------------------------------------------------
# 存储镜像：把 storage_files/ 打包成 FAT 镜像，烧写到 storage 分区
#   idf.py storage-flash     首次使用/需要重置文件时执行
# 故意不加 FLASH_IN_PROJECT：普通 idf.py flash 不会覆盖用户已拷贝的 WAV
# ---------------------------------------------------------------------------
fatfs_create_rawflash_image(storage "${CMAKE_CURRENT_SOURCE_DIR}/storage_files" PRESERVE_TIME)
