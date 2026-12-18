include_guard(GLOBAL)

include(${PROJECT_SOURCE_DIR}/cmake/CFlex.cmake)

cflex_set_cxx_flags(
    GLOBAL
        /EHsc # Enable unwind semantics
        /DWIN32_LEAN_AND_MEAN # Exclude rarely-used Windows headers
        /D_WIN32_WINNT=0x0A00 # Set minimum Windows version to Windows 10
    PRIVATE
        /W4 # Enable level 4 warnings
        /WX # Treat warnings as errors
        /w45038 # Set level 4 to warning: "data member 'member1' will be initialized after data member 'member2'"
        /permissive- # Enable conformance mode
        /volatile:iso # Enable ISO volatile semantics
)

cflex_set_cxx_flags(
    BUILD_TYPES Debug
    GLOBAL
        /Od # Disable optimizations
        /Zi # Generate debug information in PDB format
        /JMC # Enable just my code
)

cflex_set_cxx_flags(
    BUILD_TYPES Release
    GLOBAL
        /O2 # Enable optimizations
        /Zi # Generate debug information in PDB format
        /DNDEBUG # Disable assertions
)

cflex_set_cxx_flags(
    BUILD_TYPES ASan
    GLOBAL
        /fsanitize=address # Enable address sanitizer
        /Od # Disable optimizations
        /Zi # Generate debug information in PDB format
)

cflex_set_linker_flags(
    BUILD_TYPES Debug
    GLOBAL
        /DEBUG # Generate debug information in PDB format
)

cflex_set_linker_flags(
    BUILD_TYPES Release
    GLOBAL
        /DEBUG # Generate debug information in PDB format
        /INCREMENTAL:NO # Disable incremental linking
        /OPT:REF # Remove unreferenced functions and data, which /DEBUG otherwise keeps
        /OPT:ICF # Fold identical functions and data, which /DEBUG otherwise turns off
)