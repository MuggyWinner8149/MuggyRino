#include "widgets/buttons/InitMoltorinoUpdateButton.hpp"

#include "singletons/MuggyRinoUpdater.hpp"
#include "widgets/Window.hpp"
#include "widgets/buttons/PixmapButton.hpp"

namespace chatterino {

void initMoltorinoUpdateButton(PixmapButton &button,
                               const std::function<void()> &relayout,
                               pajlada::Signals::SignalHolder &signalHolder)
{
    button.hide();

    auto &updater = MuggyRinoUpdater::instance();
    button.setPixmap(QPixmap(":/buttons/update.png"));
    button.setToolTip(QStringLiteral("MuggyRino update available"));
    button.setAccessibleName(QStringLiteral("MuggyRino update available"));
    QObject::connect(&button, &Button::leftClicked, &button, [&button] {
        MuggyRinoUpdater::instance().showDialog(button.window(), false);
    });

    auto updateButton = [&button, relayout, &updater] {
        auto *window = qobject_cast<Window *>(button.window());
        const bool shouldShow =
            window && window->getType() == WindowType::Popup &&
            (updater.hasActivePackage() || updater.hasCompatibleDownload());
        if (shouldShow)
        {
            const auto label = updater.indicatorTooltip();
            button.setToolTip(label);
            button.setAccessibleName(label);
        }
        const bool visibilityChanged = button.isHidden() == shouldShow;
        button.setVisible(shouldShow);
        if (visibilityChanged)
        {
            relayout();
        }
    };

    updateButton();
    signalHolder.managedConnect(updater.changed, updateButton);
}

}
