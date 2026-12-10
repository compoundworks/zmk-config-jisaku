/*
 * conic: the stick's driver gate, shared by both halves.
 * Left: analog-input mv-deadzone (the driver reports nothing while |offset| < this, so the left
 *       half's input goes quiet and both halves can still go to sleep).
 * Right: the conic input processor adds it back (stick-gate-mv), so the conic core sees the real
 *       offset in mV. The core's own inner deadzone (stick_deadzone_inner, default 75 permille of
 *       1600 mV = 120 mV, the old mv-deadzone) decides where motion starts.
 * Keep it above the measured noise at rest (about +-15 mV, 2026-11-29) and below 120.
 */
#define CONIC_STICK_GATE_MV 30
