// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/account_health/account_health_badge_core.h"
#include "ayu/features/account_health/batch_spambot_audit_core.h"
#include "base/basic_types.h"
#include "base/timer.h"

#include <QtCore/QString>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::AccountHealth {

enum class SpamStatus : int {
	Unknown = 0,
	Checking = 1,
	Clean = 2,
	LimitedTemp = 3,
	LimitedPermanent = 4,
	Error = 5,
};

struct HealthInfo {
	uint64 userId = 0;
	SpamStatus status = SpamStatus::Unknown;
	QString summary;
	QString rawReply;
	int checkedAt = 0;
};

class SpamBotChecker final {
public:
	static SpamBotChecker &Instance();

	void initialize();
	void shutdown();

	[[nodiscard]] HealthInfo healthFor(uint64 userId) const;
	[[nodiscard]] bool isChecking(uint64 userId) const;
	[[nodiscard]] bool isAnyChecking() const;

	void checkAccount(uint64 userId);
	void checkAllAccounts();
	void startBatchAudit();
	void cancelBatchAudit();
	[[nodiscard]] BatchAuditProgress batchAuditProgress() const noexcept {
		return _batchQueue.progress();
	}
	[[nodiscard]] bool isBatchAuditing() const noexcept {
		return _batchQueue.progress().isActive();
	}
	void openSpamBotChat(
		not_null<Window::SessionController*> controller,
		uint64 userId);

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

	// Unified 4-state semantic badge resolver (Clean / Under Review / Temp Limited / Restricted).
	[[nodiscard]] SemanticBadgeResult semanticBadgeFor(uint64 userId) const;
	[[nodiscard]] static QString FormatSemanticBadgeLabel(
		const SemanticBadgeResult &res,
		bool includeElapsed = true);

private:
	SpamBotChecker();

	void startWithPeer(uint64 userId, PeerId botPeerId);
	void pollReply(uint64 userId, PeerId botPeerId, int beforeMsgId, int attempt);
	void finishCheck(
		uint64 userId,
		SpamStatus status,
		const QString &summary,
		const QString &rawReply,
		bool persist);

	bool _initialized = false;
	bool _shuttingDown = false;
	std::unordered_map<uint64, HealthInfo> _cache;
	std::unordered_set<uint64> _checking;
	std::unordered_map<uint64, std::shared_ptr<bool>> _checkTokens;
	BatchAuditQueue _batchQueue;
	base::Timer _batchJitterTimer;
	rpl::event_stream<> _changes;

};

} // namespace Ayu::AccountHealth
