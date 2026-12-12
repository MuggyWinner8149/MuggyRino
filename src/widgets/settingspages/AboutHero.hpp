// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include <QPixmap>
#include <QWidget>

class QLabel;

namespace chatterino {

class AboutHero final : public QWidget
{
public:
    explicit AboutHero(const QString &buildLine, QWidget *parent = nullptr);

    void setTextureEnabled(bool enabled);

protected:
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void refreshTypography();
    void rebuildBackdrop(qreal dpr);

    QLabel *title_{};
    QLabel *description_{};
    QLabel *build_{};
    bool textured_ = true;
    QSize cachedSize_;
    QPixmap backdrop_;
};

}  // namespace chatterino
