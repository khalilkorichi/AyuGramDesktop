// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ayu_worker.h"

#include "ayu/data/entities.h"
#include "ayu/ayu_settings.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "apiwrap.h"

namespace AyuWorker {
namespace {

constexpr auto kInterval = crl::time(3000);
constexpr auto kStayOnlineHeartbeatSec = 45;

std::unordered_map<ID, bool> state;
std::unordered_map<ID, int> lastStayOnlineSent;

void RunOnce();

base::Timer &WorkerTimer() {
	static auto timer = base::Timer([] {
		RunOnce();
	});
	return timer;
}

void LateInit() {
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			const auto id = session->userId().bare;
			state[id] = true;
		}
	}
}

void RunOnce() {
	if (!Core::IsAppLaunched()
		|| !Core::App().domain().started()
		|| Core::Quitting()) {
		return;
	}

	if (state.empty()) {
		LateInit();
	}

	const auto t = base::unixtime::now();

	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account) {
			if (const auto session = account->maybeSession()) {
				const auto id = session->userId().bare;
				if (!state.contains(id)) {
					state[id] = true;
				}

				const auto &stayOnline = AyuSettings::stayOnline(session);
				if (stayOnline.isEffectiveActive()) {
					const auto lastSent = lastStayOnlineSent.contains(id)
						? lastStayOnlineSent[id]
						: 0;
					if (t - lastSent >= kStayOnlineHeartbeatSec) {
						session->api().request(MTPaccount_UpdateStatus(
							MTP_bool(false)
						)).send();
						lastStayOnlineSent[id] = t;
						DEBUG_LOG(("[AyuGram] Stay Online heartbeat for account %1").arg(id));
					}
					continue;
				}

				const auto &ghost = AyuSettings::ghost(session);
				if (!ghost.sendOfflinePacketAfterOnline()) {
					continue;
				}

				if (state[id] || session->user()->lastseen().isOnline(t)) {
					session->api().request(MTPaccount_UpdateStatus(
						MTP_bool(true)
					)).send();
					state[id] = false;

					DEBUG_LOG(("[AyuGram] Sent offline for account with id %1").arg(id));
				}
			}
		}
	}
}

} // namespace

void markAsOnline(not_null<Main::Session*> session) {
	state[session->userId().bare] = true;
	WorkerTimer().cancel();
	WorkerTimer().callEach(kInterval);
}

void initialize() {
	WorkerTimer().callEach(kInterval);
}

} // namespace AyuWorker
