#include "widgets/buttons/InitMoltorinoUpdateButton.hpp"

#include "singletons/MuggyRinoUpdater.hpp"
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
        const bool shouldShow = updater.hasCompatibleDownload();
        if (shouldShow)
        {
            const auto label = QStringLiteral("MuggyRino %1 is available")
                                   .arg(updater.availableVersion());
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
