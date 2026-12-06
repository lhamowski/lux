#include <lux/support/debug.hpp>

#ifdef _WIN32
#include <Windows.h>
#include <crtdbg.h>

#include <array>
#include <cstdlib>
#endif

namespace lux {

#ifdef _WIN32
bool is_debugger_attached()
{
    return IsDebuggerPresent() != FALSE;
}
#endif

void disable_debug_dialogs()
{
#ifdef _WIN32
    if (lux::is_debugger_attached())
    {
        return; // Keep the dialogs, so "Retry" breaks into the debugger
    }

    // assert() reports to stderr instead of a message box
    _set_error_mode(_OUT_TO_STDERR);

#ifdef _DEBUG
    // Debug CRT reports (_ASSERT, _RPT, CRT errors) go to stderr and the debugger output instead of a dialog.
    // These functions only exist in the debug CRT.
    constexpr std::array report_types{_CRT_WARN, _CRT_ERROR, _CRT_ASSERT};
    for (const int report_type : report_types)
    {
        _CrtSetReportMode(report_type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(report_type, _CRTDBG_FILE_STDERR);
    }
#endif

    // abort() without the "abort() has been called" dialog and without Windows Error Reporting
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

    // Crashes without the system "program has stopped working" box
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
}

} // namespace lux
