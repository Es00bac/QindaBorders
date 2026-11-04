// SPDX-License-Identifier: GPL-3.0-or-later
#include "eireceiver.h"

#include <QLoggingCategory>
#include <QSocketNotifier>

#include <libei.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(lcEi, "qindaborders.ei")

namespace QindaBorders {

EiReceiver::EiReceiver(QObject *parent)
    : QObject(parent)
{
}

EiReceiver::~EiReceiver()
{
    stop();
}

bool EiReceiver::start(int fd)
{
    stop();
    m_ei = ei_new_receiver(this);
    if (!m_ei) {
        ::close(fd);
        return false;
    }
    ei_configure_name(m_ei, "qindaborders");
    // ei_setup_backend_fd takes ownership of fd on success and failure alike.
    if (const int rc = ei_setup_backend_fd(m_ei, fd); rc != 0) {
        qCWarning(lcEi) << "ei_setup_backend_fd failed" << rc;
        ei_unref(m_ei);
        m_ei = nullptr;
        return false;
    }
    m_notifier = new QSocketNotifier(ei_get_fd(m_ei), QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &EiReceiver::dispatch);
    dispatch();
    return true;
}

void EiReceiver::stop()
{
    delete m_notifier;
    m_notifier = nullptr;
    if (m_ei) {
        ei_unref(m_ei);
        m_ei = nullptr;
    }
}

void EiReceiver::dispatch()
{
    if (!m_ei)
        return;
    ei_dispatch(m_ei);
    bool lost = false;
    while (ei_event *event = ei_get_event(m_ei)) {
        switch (ei_event_get_type(event)) {
        case EI_EVENT_SEAT_ADDED:
            ei_seat_bind_capabilities(ei_event_get_seat(event), EI_DEVICE_CAP_POINTER, EI_DEVICE_CAP_KEYBOARD,
                                      EI_DEVICE_CAP_BUTTON, EI_DEVICE_CAP_SCROLL, nullptr);
            break;
        case EI_EVENT_DISCONNECT:
            lost = true;
            break;
        case EI_EVENT_POINTER_MOTION:
            Q_EMIT motion(ei_event_pointer_get_dx(event), ei_event_pointer_get_dy(event));
            break;
        case EI_EVENT_BUTTON_BUTTON:
            Q_EMIT button(ei_event_button_get_button(event), ei_event_button_get_is_press(event));
            break;
        case EI_EVENT_SCROLL_DISCRETE:
            Q_EMIT scrollDiscrete(ei_event_scroll_get_discrete_dx(event), ei_event_scroll_get_discrete_dy(event));
            break;
        case EI_EVENT_SCROLL_DELTA:
            Q_EMIT scrollDelta(ei_event_scroll_get_dx(event), ei_event_scroll_get_dy(event));
            break;
        case EI_EVENT_KEYBOARD_KEY:
            Q_EMIT key(ei_event_keyboard_get_key(event), ei_event_keyboard_get_key_is_press(event));
            break;
        default:
            break;
        }
        ei_event_unref(event);
    }
    if (lost) {
        qCInfo(lcEi) << "EIS disconnected";
        stop();
        Q_EMIT disconnected();
    }
}

} // namespace QindaBorders
