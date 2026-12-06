#pragma once

namespace lux {

#ifdef _WIN32
/**
 * @brief Returns true when a debugger is attached to the process. Windows only.
 */
bool is_debugger_attached();
#endif

/**
 * @brief Stops the process from blocking on modal error dialogs, for tests, CI and other unattended runs.
 *
 * On Windows a failed assert(), a debug CRT report, abort() or a crash each show a dialog ("Debug Assertion
 * Failed!", "Debug Error! abort() has been called", "program has stopped working") and the process waits until
 * someone closes it. After this call:
 * - assert() and debug CRT reports are written to stderr and to the debugger output instead of a dialog;
 * - abort() terminates without a dialog and without Windows Error Reporting;
 * - a crash terminates without the system error box.
 *
 * When a debugger is attached the call does nothing, so "Retry" still breaks into the debugger on a failed assert.
 * On other platforms it does nothing either: assert() and abort() never show dialogs there.
 *
 * Call it once at startup, before any assert can fire.
 */
void disable_debug_dialogs();

} // namespace lux
