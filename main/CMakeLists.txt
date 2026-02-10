idf_component_register(
    SRCS "main.c" "usb_descriptors.c" "protocol.c" "pcm_buffer.c" "cdc_handler.c" "audio_handler.c"
    INCLUDE_DIRS "."
    REQUIRES esp_tinyusb driver esp_timer
)

# Ensure our project-level tusb_config.h is found BEFORE the component's version.
# This allows us to override/extend TinyUSB configuration for audio class support.
target_include_directories(${COMPONENT_LIB} BEFORE PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# CRITICAL: Also inject our tusb_config.h into the espressif__tinyusb component.
# Without this, audio_device.c in espressif__tinyusb won't see CFG_TUD_AUDIO=1
# and the audio class functions will be compiled as empty stubs.
idf_build_get_property(build_components BUILD_COMPONENTS)
if(espressif__tinyusb IN_LIST build_components)
    idf_component_get_property(tusb_lib espressif__tinyusb COMPONENT_LIB)
    # Insert our include dir BEFORE the esp_tinyusb one so our tusb_config.h wins
    target_include_directories(${tusb_lib} BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
elseif(tinyusb IN_LIST build_components)
    idf_component_get_property(tusb_lib tinyusb COMPONENT_LIB)
    target_include_directories(${tusb_lib} BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# Also inject into esp_tinyusb wrapper component itself
if(espressif__esp_tinyusb IN_LIST build_components)
    idf_component_get_property(esp_tusb_lib espressif__esp_tinyusb COMPONENT_LIB)
    target_include_directories(${esp_tusb_lib} BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
elseif(esp_tinyusb IN_LIST build_components)
    idf_component_get_property(esp_tusb_lib esp_tinyusb COMPONENT_LIB)
    target_include_directories(${esp_tusb_lib} BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()