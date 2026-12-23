#pragma once

#include <QMessageBox>

#include "deliver_choice.hpp"

namespace rudra::app {

// Ask before committing a fallback. A format chosen explicitly on Export
// already has its own signal summary and does not inherit Deliver's setting.
inline bool confirm_movie_transfer(QWidget* parent, const DeliverChoice& requested, const DeliverChoice& effective) {
    if (requested.output != "movie" || effective.output != "movie" || requested.encoding == effective.encoding)
        return true;
    return QMessageBox::question(parent, "Movie transfer",
                                 QStringLiteral("This source and format use %1. You selected %2. Continue with %1?")
                                     .arg(effective.encoding.toUpper(), requested.encoding.toUpper()),
                                 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes;
}

}  // namespace rudra::app
