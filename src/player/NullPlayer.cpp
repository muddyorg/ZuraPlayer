#include "NullPlayer.h"
#include <algorithm>
#include <filesystem>

NullPlayer::NullPlayer() {
    QueryPerformanceFrequency(&m_qpf);
    QueryPerformanceCounter(&m_last);
}

bool NullPlayer::open(const std::wstring& path) {
    m_snap = {};
    m_snap.duration = 225.0;
    m_snap.volume = 100.0;
    m_snap.speed = m_speed;
    m_snap.title = std::filesystem::path(path).filename().wstring();
    m_snap.state = PlayState::Paused;
    QueryPerformanceCounter(&m_last);
    return true;
}

bool NullPlayer::openAt(const std::wstring& path, double startSeconds) {
    if (!open(path)) return false;
    if (startSeconds > 0.0) {
        m_snap.position = std::clamp(startSeconds, 0.0, m_snap.duration);
    }
    return true;
}

void NullPlayer::play() {
    if (m_snap.state == PlayState::Idle || m_snap.state == PlayState::Ended) return;
    m_snap.state = PlayState::Playing;
}

void NullPlayer::pause() {
    if (m_snap.state == PlayState::Playing) m_snap.state = PlayState::Paused;
}

void NullPlayer::togglePause() {
    if (m_snap.state == PlayState::Playing) {
        pause();
    } else {
        play();
    }
}

void NullPlayer::stop() {
    const double volume = m_snap.volume;
    const bool muted = m_snap.muted;

    m_snap = {};
    m_snap.volume = volume;
    m_snap.muted = muted;
    m_snap.state = PlayState::Idle;
}

void NullPlayer::seek(double seconds) {
    m_snap.position = std::clamp(seconds, 0.0, m_snap.duration);
    if (m_snap.position >= m_snap.duration) m_snap.state = PlayState::Ended;
}

void NullPlayer::setVolume(double volume) {
    m_snap.volume = std::clamp(volume, 0.0, 100.0);
    if (m_snap.volume > 0.0) m_snap.muted = false;
}

void NullPlayer::setMuted(bool muted) {
    m_snap.muted = muted;
}

void NullPlayer::setSpeed(double speed) {
    m_speed = std::clamp(speed, 0.1, 4.0);
    m_snap.speed = m_speed;
}

void NullPlayer::tick() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const double dt = double(now.QuadPart - m_last.QuadPart) / double(m_qpf.QuadPart);
    m_last = now;

    if (m_snap.state != PlayState::Playing) return;

    m_snap.position += dt * m_speed;
    if (m_snap.position >= m_snap.duration) {
        m_snap.position = m_snap.duration;
        m_snap.state = PlayState::Ended;
    }
}

PlayerSnapshot NullPlayer::snapshot() const {
    return m_snap;
}
