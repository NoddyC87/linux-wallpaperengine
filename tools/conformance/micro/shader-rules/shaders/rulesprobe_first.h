// Conformance probe include. Uses a uniform that the shader only declares after including this
// file, and includes the second file, which the shader also includes.
#include "rulesprobe_second.h"

float probeLater() { return u_Later; }
