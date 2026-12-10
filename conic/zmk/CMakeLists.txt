# Conic: the ZMK side (conic/zmk). See NOTES.md.
#
# The sources go into ZMK's own `app` library with target_sources(app ...), not into a
# zephyr_library() of their own. Reason (NOTES.md, check A): ZMK listeners are called in
# the order of the `.event_subscription` section, which is link order. `app` is created by
# Zephyr (cmake/modules/kernel.cmake) before module CMake files run, and ZMK's own
# app/CMakeLists.txt adds its sources after find_package(Zephyr) returns, so sources added
# here come before all of ZMK's in libapp.a. A separate zephyr_library() would be linked
# after `app` (ZEPHYR_LIBS order) and its listeners would come after ZMK's.

if(CONFIG_CONIC)
  if(NOT TARGET app)
    message(FATAL_ERROR "conic: the 'app' target does not exist yet; check A no longer holds")
  endif()

  set(CONIC_ZMK_DIR ${CMAKE_CURRENT_SOURCE_DIR})

  target_include_directories(app PRIVATE ${CONIC_ZMK_DIR}/include)
  # conic core headers (types and constants; the sources are only built with CONFIG_CONIC_CORE)
  target_include_directories(app PRIVATE ${CONIC_ZMK_DIR}/../core/include ${CONIC_ZMK_DIR}/../core/gen)

  # Keep conic_keys.c FIRST: its subscription must precede ZMK's hold-tap / combo / keymap.
  if(CONFIG_CONIC_KEY_LISTENER)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/conic_keys.c)
  endif()

  target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/conic_zmk.c)
  target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/reboot.c)

  if(CONFIG_CONIC_LINK_USB)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/link_uart.c)
  endif()

  # The conic core (conic/core, read-only here) and its HAL. conic/core/gen/conic_schema.h is
  # committed, so nothing is generated at build time.
  if(CONFIG_CONIC_CORE)
    set(CONIC_CORE_DIR ${CONIC_ZMK_DIR}/../core)
    file(GLOB CONIC_CORE_SOURCES ${CONIC_CORE_DIR}/src/*.c)
    list(SORT CONIC_CORE_SOURCES)
    target_sources(app PRIVATE
      ${CONIC_CORE_SOURCES}
      ${CONIC_ZMK_DIR}/src/core_glue.c
      ${CONIC_ZMK_DIR}/src/hal_keymap.c
      ${CONIC_ZMK_DIR}/src/hal_device.c
      ${CONIC_ZMK_DIR}/src/lock.c
      ${CONIC_ZMK_DIR}/src/trackpad_iqs5xx.c
      ${CONIC_ZMK_DIR}/src/input_processor.c
      ${CONIC_ZMK_DIR}/src/behavior_pointer_mod.c
      ${CONIC_ZMK_DIR}/src/behavior_encoder.c
      ${CONIC_ZMK_DIR}/src/board_defaults.c
      ${CONIC_ZMK_DIR}/gen/board_defaults_data.c
    )
    if(CONFIG_CONIC_LINK_BLE OR CONFIG_CONIC_TYPING_TEST)
      target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/link_ble_queue.c)
    endif()
    target_sources_ifdef(CONFIG_CONIC_LINK_BLE app PRIVATE ${CONIC_ZMK_DIR}/src/link_ble.c)
  endif()

  # Typing behaviors from the conic tables (NOTES.md "打鍵のふるまい"). Listener order matters:
  # conic_keys (above) -> typing_hold_tap -> typing_combo -> typing_tap_dance, all before ZMK's
  # (same relative order as ZMK's hold-tap -> combo -> tap-dance). Checked after the build.
  if(CONFIG_CONIC_TYPING)
    target_sources(app PRIVATE
      ${CONIC_ZMK_DIR}/src/typing_hold_tap.c
      ${CONIC_ZMK_DIR}/src/typing_combo.c
      ${CONIC_ZMK_DIR}/src/typing_tap_dance.c
      ${CONIC_ZMK_DIR}/src/typing_sticky_key.c
      ${CONIC_ZMK_DIR}/src/typing_mod_morph.c
      ${CONIC_ZMK_DIR}/src/typing_macro.c
      ${CONIC_ZMK_DIR}/src/typing_common.c
    )
    target_sources_ifdef(CONFIG_CONIC_TYPING_TEST app PRIVATE ${CONIC_ZMK_DIR}/src/typing_test.c)
  endif()

  if(CONFIG_CONIC_SLEEP)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/sleep.c)
  endif()

  if(CONFIG_CONIC_SLEEP AND CONFIG_ZMK_SPLIT AND NOT CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/behavior_sleep_time.c)
  endif()

  if(CONFIG_CONIC_PERIPHERAL_CMD)
    target_sources(app PRIVATE ${CONIC_ZMK_DIR}/src/peripheral_cmd.c)
  endif()

  if(CONFIG_CONIC_LISTENER_ORDER_CHECK)
    set_property(GLOBAL APPEND PROPERTY extra_post_build_commands
      COMMAND ${PYTHON_EXECUTABLE} ${CONIC_ZMK_DIR}/scripts/check_listener_order.py
              --nm ${CMAKE_NM}
              --elf ${ZEPHYR_BINARY_DIR}/${CONFIG_KERNEL_BIN_NAME}.elf
              --out ${ZEPHYR_BINARY_DIR}/conic_listener_order.txt
    )
  endif()
endif()
