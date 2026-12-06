function(accessibilitybridge_check_accesskit)
    get_target_property(header_dir accesskit-static INTERFACE_INCLUDE_DIRECTORIES)
    get_target_property(archive accesskit-static IMPORTED_LOCATION)
    file(SHA256 "${header_dir}/accesskit.h" header_hash)
    file(SHA256 "${archive}" archive_hash)
    if(NOT header_hash STREQUAL "1a99c7a8dac2f5b4fa99ab323d0274ab5a3bbac8bee02220ef941cde4d36af4f"
       OR NOT (archive_hash STREQUAL "ab4a59fbb2fdb19b32191a755a64c87755a742d1850f00445d7f555d6dba0451"
               OR archive_hash STREQUAL "317df846c2de5919acef0b4ca49b44a537ce6810409bea34a0f8aa0a98e38bd2"))
        message(FATAL_ERROR "The macOS adapter requires the official AccessKit C 0.23.0 header and static archive")
    endif()
endfunction()
