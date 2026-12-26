// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/account_health/spambot_appeal_core.h"
#include "base/basic_types.h"
#include "base/timer.h"

#include <QtCore/QMetaObject>
#include <QtCore/QString>
#include <memory>
#include <unordered_map>

namespace Ayu::AccountHealth {

struct AppealSnapshot {
	AppealState state = AppealState::Idle;
	QString statusMessage;
	QString captchaUrl;
	int64 cooldownRemainingSec = 0;
	int stepProgress = 0; // 0..5
	bool active = false;
	bool autoWatchingCaptcha = false;
};

class SpamBotAppealManager final {
public:
	static SpamBotAppealManager &Instance();

	void initialize();
	void clearSession(uint64 accountId);

	void startAppeal(uint64 accountId, const QString &appealText);
	void resumeAfterCaptcha(uint64 accountId, bool softAutoCheck = false);
	void cancelAppeal(uint64 accountId);

	void openCaptchaUrl(uint64 accountId);
	void copyCaptchaUrl(uint64 accountId) const;

	[[nodiscard]] AppealSnapshot snapshotFor(uint64 accountId) const;
	[[nodiscard]] QString defaultDraftText() const;
	[[nodiscard]] QString generateVariedDraftText(uint64 accountId);

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	struct SessionRuntime {
		PeerId botPeerId = 0;
		MsgId lastProcessedMsgId = 0;
		mtpRequestId pendingRequestId = 0;
		uint64 generation = 0;
		bool resolving = false;
		bool captchaLinkOpened = false;
		std::unique_ptr<base::Timer> sendTimer;
		std::unique_ptr<base::Timer> timeoutTimer;
		std::unique_ptr<base::Timer> focusCheckTimer;
		QMetaObject::Connection appFocusConn;
		rpl::lifetime lifetime;
	};

	SpamBotAppealManager();

	void ensureCooldownRestored(uint64 accountId);
	void persistCooldownNow(uint64 accountId);
	void startWithPeer(uint64 accountId, PeerId botPeerId, const QString &appealText, uint64 generation);
	void executeStepAction(uint64 accountId, const AppealStepAction &action);
	void sendBotText(uint64 accountId, const QString &text, uint64 generation);
	void attachCaptchaFocusWatcher(uint64 accountId, SessionRuntime &rt);
	void cleanupRuntime(uint64 accountId);

	bool _initialized = false;
	uint64 _nextGeneration = 0;
	uint64 _variationCounter = 0;
	SpamBotAppealCore _core;
	std::unordered_map<uint64, std::unique_ptr<SessionRuntime>> _runtimes;
	std::unordered_map<uint64, QString> _overrideError;
	rpl::event_stream<> _changes;
};

} // namespace Ayu::AccountHealth
