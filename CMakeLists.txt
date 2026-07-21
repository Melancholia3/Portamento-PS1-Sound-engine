cmake_minimum_required(VERSION 3.21)

project(
	soundengine
	LANGUAGES    C ASM
	VERSION      1.0.0
	DESCRIPTION  "PS1 sound engine - vertical slice"
)

file(GLOB _sources src/*.c src/playback/*.c)
psn00bsdk_add_executable(soundengine GPREL ${_sources})
target_include_directories(soundengine PRIVATE include)


# Paste here the contents of "include_in_cmake.txt" 

psn00bsdk_target_incbin(soundengine PRIVATE song_data ${CMAKE_SOURCE_DIR}/output/sirens/sirens.tnt)
psn00bsdk_target_incbin(soundengine PRIVATE sample_00 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/00_OOOOOOOOOUHREW.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_01 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/01_PIANORIFFA.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_02 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/02_PIANORIFFB.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_03 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/03_AAAHREW.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_04 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/04_SATURDAY01REW.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_05 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/05_DDACID03.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_06 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/06_DDACID03BIS.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_07 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/07_DDSYNTH17.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_08 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/08_DDDRUMLOOP74.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_09 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/09_DDSNARE16.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_10 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/10_DDHIHAT06.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_11 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/11_DDCHORD01.spu)
psn00bsdk_target_incbin(soundengine PRIVATE sample_12 ${CMAKE_SOURCE_DIR}/output/sirens/adpcm/12_DDVOICE13.spu)


install(FILES ${PROJECT_BINARY_DIR}/soundengine.exe TYPE BIN)