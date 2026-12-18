cmake_minimum_required(VERSION 3.13 FATAL_ERROR)

set(CFLEX_VERSION 0.2.0)

macro(cflex_message mode)
    message(${mode} "CFlex: ${ARGN}")
endmacro()

# Check if CFlex has already been initialized
get_property(CFLEX_ALREADY_INITIALIZED GLOBAL PROPERTY CFLEX_INITIALIZED SET)
if(CFLEX_ALREADY_INITIALIZED)

    # Retrieve the previously initialized version of CFlex
    get_property(
        CFLEX_ALREADY_INITIALIZED_VERSION
        GLOBAL
        PROPERTY CFLEX_INITIALIZED_VERSION
    )

    # Check if a newer version is being used by dependent projects
    if(CFLEX_ALREADY_INITIALIZED_VERSION VERSION_LESS CFLEX_VERSION)
        cflex_message(STATUS "\
A newer version of CFlex (${CFLEX_VERSION}) has been detected in a dependent project.\n\
However, only one version can be active at a time, so the first loaded version (${CFLEX_ALREADY_INITIALIZED_VERSION}) will be used.\n\
It is recommended to update CFlex to the newer version (${CFLEX_VERSION}) to maintain consistency.")
    endif()
    return()
endif()

set_property(GLOBAL PROPERTY CFLEX_INITIALIZED TRUE)
set_property(GLOBAL PROPERTY CFLEX_INITIALIZED_VERSION "${CFLEX_VERSION}")

cflex_message(STATUS "${CFLEX_VERSION} initialized successfully.")

set(CFLEX_LOG_BUILD_OPTIONS ON CACHE BOOL "Log build options")

function(_cflex_get_unique_project_id project_id)
    string(MD5 project_hash "${PROJECT_SOURCE_DIR}")
    string(SUBSTRING ${project_hash} 0 8 project_hash)
    set(project_id_value "${PROJECT_NAME}_${project_hash}")
    string(TOUPPER "${project_id_value}" project_id_value)
    set(${project_id} "${project_id_value}" PARENT_SCOPE)
endfunction()

macro(_cflex_list_to_string list)
    string(REPLACE ";" " " ${list} "${${list}}")
endmacro()

# Target flags are stored in global properties rather than in the cache.
# Global properties are not persisted between CMake runs, so removing a
# cflex_set_* call (or changing its scope) takes effect on the next configure.
function(_cflex_get_stored_flags out_var name)
    get_property(is_set GLOBAL PROPERTY "${name}" SET)
    if(is_set)
        get_property(value GLOBAL PROPERTY "${name}")
        set(${out_var} "${value}" PARENT_SCOPE)
    else()
        unset(${out_var} PARENT_SCOPE)
    endif()
endfunction()

macro(_cflex_set_build_options flag_name)
    set(multi_value_args PUBLIC PRIVATE INTERFACE GLOBAL)
    set(one_value_arg BUILD_TYPE)
    cmake_parse_arguments(
        arg
        ""
        "${one_value_arg}"
        "${multi_value_args}"
        ${ARGN}
    )

    string(TOUPPER "${arg_BUILD_TYPE}" build_type_upper)

    # Generate a unique flag name based on the project hash and project name
    _cflex_get_unique_project_id(project_id)
    set(internal_flag_name "${project_id}_${flag_name}")

    # Apply INTERNAL flags
    foreach(scope IN ITEMS PUBLIC PRIVATE INTERFACE)
        if(DEFINED arg_${scope})
            if(build_type_upper)
                set(var_name
                    "CFLEX_${internal_flag_name}_${build_type_upper}_${scope}"
                )
            else()
                set(var_name "CFLEX_${internal_flag_name}_${scope}")
            endif()
            set_property(GLOBAL PROPERTY "${var_name}" ${arg_${scope}})
        endif()
    endforeach()

    # Apply GLOBAL flags (overwrite existing values).
    # Only when GLOBAL was actually passed: cmake_parse_arguments leaves
    # arg_GLOBAL undefined otherwise, so the list-to-string conversion must
    # happen inside this branch (doing it earlier would define arg_GLOBAL as ""
    # and wipe CMAKE_<LANG>_FLAGS[_<CONFIG>] on every call).
    if(DEFINED arg_GLOBAL)
        _cflex_list_to_string(arg_GLOBAL)
        if(build_type_upper)
            set(var_name "CMAKE_${flag_name}_${build_type_upper}")
        else()
            set(var_name "CMAKE_${flag_name}")
        endif()
        set(${var_name} ${arg_GLOBAL} CACHE STRING "" FORCE)
    endif()
endmacro()

macro(_cflex_dispatch_build_options flag_name)
    set(multi_value_args
        BUILD_TYPES
        PUBLIC
        PRIVATE
        INTERFACE
        GLOBAL
    )

    cmake_parse_arguments(arg "" "" "${multi_value_args}" ${ARGN})

    # Forward only the parsed scope values, not the raw ARGN. The inner parser
    # does not know BUILD_TYPES, so forwarding ARGN would make it swallow
    # "BUILD_TYPES <types>..." as flags whenever it follows a scope keyword
    # (e.g. PRIVATE -Wall BUILD_TYPES Debug).
    set(scope_args "")
    foreach(scope IN ITEMS PUBLIC PRIVATE INTERFACE GLOBAL)
        if(DEFINED arg_${scope})
            list(APPEND scope_args ${scope} ${arg_${scope}})
        endif()
    endforeach()

    # Apply flags for each build type if specified, otherwise apply to all build types
    if(NOT arg_BUILD_TYPES)
        _cflex_set_build_options(${flag_name} ${scope_args})
    else()
        foreach(build_type IN ITEMS ${arg_BUILD_TYPES})
            _cflex_set_build_options(${flag_name} BUILD_TYPE ${build_type} ${scope_args})
        endforeach()
    endif()
endmacro()

# cflex_set_c_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set C compiler flags for targets. Flags can be applied to specific scopes (PUBLIC, PRIVATE, INTERFACE) or globally (GLOBAL).
#   If BUILD_TYPES is specified, flags will only apply to the specified builds type (e.g., DEBUG, RELEASE).
function(cflex_set_c_flags)
    _cflex_dispatch_build_options("C_FLAGS" ${ARGN})
endfunction()

# cflex_set_cxx_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set C++ compiler flags for targets. Flags can be applied to specific scopes (PUBLIC, PRIVATE, INTERFACE) or globally (GLOBAL).
#   If BUILD_TYPES is specified, flags will only apply to the specified builds type (e.g., DEBUG, RELEASE).
function(cflex_set_cxx_flags)
    _cflex_dispatch_build_options("CXX_FLAGS" ${ARGN})
endfunction()

# cflex_set_linker_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set linker flags for all linked target types (executable, shared, module):
#     - PUBLIC, PRIVATE, INTERFACE: Target-specific linker flags.
#     - GLOBAL: Overwrites CMAKE_{EXE,SHARED,MODULE}_LINKER_FLAGS[_<CONFIG>].
#     - BUILD_TYPE: Optional, applies flags only for the specified build type.
#   Static libraries are intentionally not included: they are created by the
#   archiver (ar, lib.exe), not the linker, so linker flags such as -Wl,...
#   would break them. Use cflex_set_static_linker_flags for archiver flags.
function(cflex_set_linker_flags)
    cflex_set_exe_linker_flags(${ARGN})
    cflex_set_module_linker_flags(${ARGN})
    cflex_set_shared_linker_flags(${ARGN})
endfunction()

# cflex_set_exe_linker_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set linker flags for executable targets:
#     - PUBLIC, PRIVATE, INTERFACE: Target-specific linker flags.
#     - GLOBAL: Overwrites CMAKE_EXE_LINKER_FLAGS[_<CONFIG>].
#     - BUILD_TYPE: Optional, applies flags only for the specified build type.
function(cflex_set_exe_linker_flags)
    _cflex_dispatch_build_options("EXE_LINKER_FLAGS" ${ARGN})
endfunction()

# cflex_set_module_linker_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set linker flags for module targets:
#     * PUBLIC, PRIVATE, INTERFACE: Target-specific linker flags.
#     * GLOBAL: Overwrites CMAKE_MODULE_LINKER_FLAGS[_<CONFIG>].
#     * BUILD_TYPE: Optional, applies flags only for the specified build type.
function(cflex_set_module_linker_flags)
    _cflex_dispatch_build_options("MODULE_LINKER_FLAGS" ${ARGN})
endfunction()

# cflex_set_shared_linker_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set linker flags for shared library targets:
#     * PUBLIC, PRIVATE, INTERFACE: Target-specific linker flags.
#     * GLOBAL: Overwrites CMAKE_SHARED_LINKER_FLAGS[_<CONFIG>].
#     * BUILD_TYPE: Optional, applies flags only for the specified build type.
function(cflex_set_shared_linker_flags)
    _cflex_dispatch_build_options("SHARED_LINKER_FLAGS" ${ARGN})
endfunction()

# cflex_set_static_linker_flags(
#   [BUILD_TYPES <build_types>...] 
#   [PUBLIC <flags>...] 
#   [PRIVATE <flags>...] 
#   [INTERFACE <flags>...] 
#   [GLOBAL <flags>...]
# )
#
#   Set linker flags for static library targets:
#     - PUBLIC, PRIVATE, INTERFACE: Target-specific linker flags.
#     - GLOBAL: Overwrites CMAKE_STATIC_LINKER_FLAGS[_<CONFIG>] (passed to the archiver).
#     - BUILD_TYPE: Optional, applies flags only for the specified build type.
function(cflex_set_static_linker_flags)
    _cflex_dispatch_build_options("STATIC_LINKER_FLAGS" ${ARGN})
endfunction()

# Apply the stored C, C++ and linker flags of <stored_scope> (optionally for a
# build type) to <target> using <target_scope>. An empty <link_type> skips
# linker flags.
function(_cflex_apply_stored_flags target target_scope stored_scope link_type build_type_upper)
    _cflex_get_unique_project_id(project_id)
    if(build_type_upper)
        set(suffix "_${build_type_upper}_${stored_scope}")
    else()
        set(suffix "_${stored_scope}")
    endif()

    _cflex_get_stored_flags(_cflex_flags "CFLEX_${project_id}_C_FLAGS${suffix}")
    if(DEFINED _cflex_flags)
        target_compile_options(${target} ${target_scope} $<$<COMPILE_LANGUAGE:C>:${_cflex_flags}>)
    endif()

    _cflex_get_stored_flags(_cflex_flags "CFLEX_${project_id}_CXX_FLAGS${suffix}")
    if(DEFINED _cflex_flags)
        target_compile_options(${target} ${target_scope} $<$<COMPILE_LANGUAGE:CXX>:${_cflex_flags}>)
    endif()

    if(link_type)
        _cflex_get_stored_flags(_cflex_flags "CFLEX_${project_id}_${link_type}_LINKER_FLAGS${suffix}")
        if(DEFINED _cflex_flags)
            target_link_options(${target} ${target_scope} ${_cflex_flags})
        endif()
    endif()
endfunction()

# cflex_configure_target(<target>)
#
#   Configure an existing target with the flags set by cflex_set_* functions.
#   This function is automatically called by cflex_add_library and cflex_add_executable.
#   For INTERFACE libraries, PUBLIC and INTERFACE flags are applied with the
#   INTERFACE scope and PRIVATE flags are skipped (nothing is compiled for them).
function(cflex_configure_target target)
    if(NOT TARGET ${target})
        cflex_message(WARNING "Target ${target} does not exist.")
        return()
    endif()

    get_target_property(target_type ${target} TYPE)

    # Map CMake target types to our flag types
    if(target_type STREQUAL "EXECUTABLE")
        set(target_type "EXE")
    elseif(target_type STREQUAL "MODULE_LIBRARY")
        set(target_type "MODULE")
    elseif(target_type STREQUAL "SHARED_LIBRARY")
        set(target_type "SHARED")
    elseif(target_type STREQUAL "STATIC_LIBRARY")
        set(target_type "STATIC")
    elseif(target_type STREQUAL "INTERFACE_LIBRARY")
        set(target_type "INTERFACE")
    else()
        cflex_message(WARNING "Unsupported target type: ${target_type} for target ${target}")
        return()
    endif()

    # Convert CMAKE_BUILD_TYPE to UPPER_CASE
    if(CMAKE_BUILD_TYPE)
        string(TOUPPER "${CMAKE_BUILD_TYPE}" build_type_upper)
    endif()

    # INTERFACE libraries have no link step of their own, so no linker flags
    if(target_type STREQUAL "INTERFACE")
        set(link_type "")
    else()
        set(link_type "${target_type}")
    endif()

    # Apply flags for each scope
    foreach(scope IN ITEMS PUBLIC PRIVATE INTERFACE)
        set(target_scope "${scope}")

        # INTERFACE libraries accept only the INTERFACE scope. Nothing is
        # compiled for them, so PRIVATE flags do not apply; PUBLIC flags are
        # meant for consumers as well, so they are applied as INTERFACE.
        if(target_type STREQUAL "INTERFACE")
            if(scope STREQUAL "PRIVATE")
                continue()
            endif()
            set(target_scope "INTERFACE")
        endif()

        # General flags
        _cflex_apply_stored_flags(${target} ${target_scope} ${scope} "${link_type}" "")

        # Build-specific flags if CMAKE_BUILD_TYPE is set
        if(CMAKE_BUILD_TYPE)
            _cflex_apply_stored_flags(${target} ${target_scope} ${scope} "${link_type}" "${build_type_upper}")
        endif()
    endforeach()

    # Warn if CMAKE_BUILD_TYPE is not set
    if(NOT CMAKE_BUILD_TYPE)
        cflex_message(
            WARNING
            "CMAKE_BUILD_TYPE is not set. Skipping build-specific flags for target ${target}."
        )
    endif()

    # Log build options if enabled
    if(CFLEX_LOG_BUILD_OPTIONS)
        # INTERFACE libraries only carry INTERFACE_* options (and before
        # CMake 3.19 reading COMPILE_OPTIONS from them is an error)
        if(target_type STREQUAL "INTERFACE")
            set(property_prefix "INTERFACE_")
        else()
            set(property_prefix "")
        endif()
        get_target_property(compile_options ${target} ${property_prefix}COMPILE_OPTIONS)
        get_target_property(link_options ${target} ${property_prefix}LINK_OPTIONS)
        
        # Log compile options
        if(compile_options AND NOT compile_options STREQUAL "NOTFOUND")
            cflex_message(STATUS "Target ${target} - Compile options: ${compile_options}")
        else()
            cflex_message(STATUS "Target ${target} - No compile options set")
        endif()
        
        # Log link options
        if(link_options AND NOT link_options STREQUAL "NOTFOUND")
            cflex_message(STATUS "Target ${target} - Link options: ${link_options}")
        else()
            cflex_message(STATUS "Target ${target} - No link options set")
        endif()
        
        # Log target type for context
        cflex_message(STATUS "Target ${target} - Type: ${target_type}")
    endif()
endfunction()

# cflex_add_library(<target> [STATIC | SHARED | MODULE] SOURCES <sources>...)
#
#   Add a library target called <target> to be built from the source files listed in the command invocation.
#   The optional <type> specifies the type of library to be created:
#     - STATIC: A static library (archive of object files).
#     - SHARED: A shared library (dynamic library loaded at runtime).
#     - MODULE: A module library (plugin loaded at runtime using dlopen-like functionality).
#   If no <type> is specified, the default is STATIC.
#   The function will automatically apply CFlex configurations to the target after creation.
function(cflex_add_library target)
    # Check if target already exists
    if(TARGET ${target})
        cflex_message(WARNING "Target ${target} already exists.")
        return()
    endif()

    set(options STATIC SHARED MODULE)
    set(multi_value_args SOURCES)
    cmake_parse_arguments(arg "${options}" "" "${multi_value_args}" ${ARGN})

    if(NOT arg_SOURCES)
        cflex_message(FATAL_ERROR "No SOURCES provided for target ${target}.")
    endif()

    # Check if multiple library types are specified
    set(lib_type_count 0)
    foreach(type IN ITEMS STATIC SHARED MODULE)
        if(arg_${type})
            math(EXPR lib_type_count "${lib_type_count} + 1")
            set(lib_type ${type})
        endif()
    endforeach()

    if(lib_type_count GREATER 1)
        cflex_message(
            FATAL_ERROR
            "Multiple library types specified for target ${target}. Please specify only one of: STATIC, SHARED, MODULE."
        )
    endif()

    # Default to STATIC if no type is specified
    if(lib_type_count EQUAL 0)
        set(lib_type "STATIC")
    endif()

    # Create library target
    add_library(${target} ${lib_type} ${arg_SOURCES})

    # Configure target
    cflex_configure_target(${target} ${ARGN})
endfunction()

# cflex_add_executable(<target> SOURCES <sources>...)
#
#   Add an executable target called <target> to be built from the source files listed in the command invocation.
#   The function will automatically apply CFlex configurations (e.g., compiler flags, linker flags) to the target after creation.
function(cflex_add_executable target)
    set(multi_value_args SOURCES)
    cmake_parse_arguments(arg "" "" "${multi_value_args}" ${ARGN})

    # Check if target already exists
    if(TARGET ${target})
        cflex_message(WARNING "Target ${target} already exists.")
        return()
    endif()

    # Create executable target
    add_executable(${target} ${arg_SOURCES})

    # Configure target
    cflex_configure_target(${target} ${ARGN})
endfunction()
