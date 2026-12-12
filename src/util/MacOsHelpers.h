#pragma once

#include <QString>

void chatterinoSetMacOsActivationPolicyProhibited();

namespace chatterino {

#ifdef Q_OS_DARWIN
QString getMacOSDefaultBrowserPath();
bool macOSPrefersReducedMotion();
#endif

}  // namespace chatterino
