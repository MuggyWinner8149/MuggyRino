#include "util/MacOsHelpers.h"

#include <AppKit/AppKit.h>
#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QUrl>
#include <QWidget>

void chatterinoSetMacOsActivationPolicyProhibited()
{
    [[NSApplication sharedApplication] setActivationPolicy:NSApplicationActivationPolicyProhibited];
}


namespace chatterino {

#ifdef Q_OS_DARWIN
bool macOSPrefersReducedMotion()
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
}

bool isMacWindowOccluded(const QWidget &window)
{
    auto *view = reinterpret_cast<NSView *>(window.effectiveWinId());
    auto *nativeWindow = [view window];
    if (!nativeWindow)
    {
        return false;
    }
    return ([nativeWindow occlusionState] & NSWindowOcclusionStateVisible) == 0;
}

void watchMacWindowOcclusion(QObject *target, int eventType)
{
    const QPointer<QObject> receiver(target);
    id observer = [[NSNotificationCenter defaultCenter]
        addObserverForName:NSWindowDidChangeOcclusionStateNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification *) {
                  if (receiver)
                  {
                      QCoreApplication::postEvent(
                          receiver.data(),
                          new QEvent(static_cast<QEvent::Type>(eventType)));
                  }
                }];
    QObject::connect(target, &QObject::destroyed, [observer] {
        [[NSNotificationCenter defaultCenter] removeObserver:observer];
    });
}

QString getMacOSDefaultBrowserPath()
{
    @autoreleasepool {
        NSURL *httpUrl = [NSURL URLWithString:@"https://"];
        NSURL *appUrl = [[NSWorkspace sharedWorkspace] URLForApplicationToOpenURL:httpUrl];
        if (appUrl == nil)
        {
            return {};
        }

        NSBundle *bundle = [NSBundle bundleWithURL:appUrl];
        NSURL *execUrl = bundle.executableURL;
        if (execUrl == nil)
        {
            return {};
        }

        return QUrl::fromNSURL(execUrl).toLocalFile();    }
}
#endif

}  // namespace chatterino
