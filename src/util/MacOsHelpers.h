#pragma once

#include <QString>

class QObject;
class QWidget;

void chatterinoSetMacOsActivationPolicyProhibited();

namespace chatterino {

#ifdef Q_OS_DARWIN
QString getMacOSDefaultBrowserPath();
bool macOSPrefersReducedMotion();
bool isMacWindowOccluded(const QWidget &window);
void watchMacWindowOcclusion(QObject *target, int eventType);
#endif

}  // namespace chatterino
