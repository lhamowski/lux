#include "test_case.hpp"

#include <lux/support/debug.hpp>

#include <catch2/catch_all.hpp>

#ifdef _WIN32
#include <Windows.h>
#include <crtdbg.h>

#include <cstdlib>
#endif

LUX_TEST_CASE("debug", "routes assert reports to stderr and turns off system error boxes", "[debug][support]")
{
#ifdef _WIN32
    if (lux::is_debugger_attached())
    {
        SKIP("Dialogs stay on under a debugger");
    }
#endif

    SECTION("Disabling debug dialogs switches every dialog source off")
    {
        REQUIRE_NOTHROW(lux::disable_debug_dialogs());

#ifdef _WIN32
        CHECK(_set_error_mode(_REPORT_ERRMODE) == _OUT_TO_STDERR);
        CHECK((GetErrorMode() & SEM_NOGPFAULTERRORBOX) != 0);
        CHECK((GetErrorMode() & SEM_FAILCRITICALERRORS) != 0);

#ifdef _DEBUG
        CHECK(_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_REPORT_MODE) == (_CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG));
        // The CRT resolves _CRTDBG_FILE_STDERR to the actual stderr handle
        CHECK(_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_REPORT_FILE) == GetStdHandle(STD_ERROR_HANDLE));
#endif
#endif
    }
}
