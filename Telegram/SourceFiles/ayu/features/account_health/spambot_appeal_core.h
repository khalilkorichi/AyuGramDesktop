// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Ayu::AccountHealth {

enum class AppealState {
	Idle,
	Starting,
	WaitingReply,
	SelectingMistake,
	Confirming,
	Denying,
	AwaitingCaptchaUser,
	AwaitingAppealText,
	Submitted,
	Failed,
	Cancelled,
};

enum class AppealActionKind {
	None,
	SendText,
	WaitForCaptchaUser,
	CompleteSubmitted,
	Fail,
	Cancel,
};

struct AppealBotMessage {
	std::string text;
	std::vector<std::string> replyButtons;
	std::vector<std::string> inlineUrls;
	std::vector<std::string> entityUrls;
};

struct AppealStepAction {
	AppealActionKind kind = AppealActionKind::None;
	AppealState newState = AppealState::Idle;
	std::string textToSend;
	int64_t delayMs = 0; // Jitter 2000..5000ms between bot steps
	std::string captchaUrl;
	std::string statusReason;
};

namespace detail {

[[nodiscard]] inline std::string ToLowerAscii(std::string s) {
	for (auto &ch : s) {
		if (ch >= 'A' && ch <= 'Z') {
			ch = static_cast<char>(ch - 'A' + 'a');
		}
	}
	return s;
}

[[nodiscard]] inline bool ContainsAny(
		const std::string &haystack,
		const std::vector<std::string> &needles) {
	const auto lower = ToLowerAscii(haystack);
	for (const auto &n : needles) {
		if (n.empty()) {
			continue;
		}
		if (lower.find(ToLowerAscii(n)) != std::string::npos
			|| haystack.find(n) != std::string::npos) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] inline bool LooksLikeVerificationUrl(const std::string &url) {
	const auto lower = ToLowerAscii(url);
	if (lower.rfind("http://", 0) != 0 && lower.rfind("https://", 0) != 0) {
		return false;
	}
	if (lower.find("telegram.org/captcha") != std::string::npos
		|| lower.find("captcha") != std::string::npos
		|| lower.find("verify") != std::string::npos
		|| lower.find("challenge") != std::string::npos
		|| lower.find("recaptcha") != std::string::npos
		|| lower.find("hcaptcha") != std::string::npos
		|| lower.find("turnstile") != std::string::npos) {
		return true;
	}
	return false;
}

[[nodiscard]] inline std::vector<std::string> ExtractUrlsFromText(const std::string &text) {
	std::vector<std::string> urls;
	std::size_t pos = 0;
	while (pos < text.size()) {
		const auto h1 = text.find("https://", pos);
		const auto h2 = text.find("http://", pos);
		const auto start = std::min(h1, h2);
		if (start == std::string::npos) {
			break;
		}
		auto end = start;
		while (end < text.size()) {
			const auto c = static_cast<unsigned char>(text[end]);
			if (c <= 0x20 || c == ')' || c == ']' || c == '>' || c == '"' || c == '\'') {
				break;
			}
			++end;
		}
		auto url = text.substr(start, end - start);
		while (!url.empty() && (url.back() == '.' || url.back() == ',' || url.back() == ';')) {
			url.pop_back();
		}
		if (!url.empty()) {
			urls.push_back(std::move(url));
		}
		pos = end;
	}
	return urls;
}

} // namespace detail

// Detects verification/captcha links across inline buttons, text entities, and raw text.
// Strictly Human-in-the-Loop: NEVER attempts to solve or bypass captcha automatically.
[[nodiscard]] inline std::optional<std::string> ExtractVerificationUrl(
		const AppealBotMessage &msg) {
	for (const auto &u : msg.inlineUrls) {
		if (detail::LooksLikeVerificationUrl(u)) {
			return u;
		}
	}
	for (const auto &u : msg.entityUrls) {
		if (detail::LooksLikeVerificationUrl(u)) {
			return u;
		}
	}
	for (const auto &u : detail::ExtractUrlsFromText(msg.text)) {
		if (detail::LooksLikeVerificationUrl(u)) {
			return u;
		}
	}
	return std::nullopt;
}

[[nodiscard]] inline std::optional<std::string> MatchReplyButton(
		const std::vector<std::string> &buttons,
		const std::vector<std::string> &keywords,
		bool exactOrLeadingWord = false) {
	for (const auto &btn : buttons) {
		if (!exactOrLeadingWord) {
			if (detail::ContainsAny(btn, keywords)) {
				return btn;
			}
		} else {
			auto trimmed = btn;
			while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
				trimmed.erase(trimmed.begin());
			}
			while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
				trimmed.pop_back();
			}
			const auto lowerBtn = detail::ToLowerAscii(trimmed);
			for (const auto &kw : keywords) {
				if (kw.empty()) continue;
				const auto lowerKw = detail::ToLowerAscii(kw);
				if (lowerBtn == lowerKw || trimmed == kw) {
					return btn;
				}
				const auto checkLead = [&](const std::string &hay, const std::string &n) {
					if (hay.size() > n.size() && hay.rfind(n, 0) == 0) {
						const auto next = static_cast<unsigned char>(hay[n.size()]);
						return next == ' ' || next == ',' || next == '!' || next == '.' || next == ':';
					}
					return false;
				};
				if (checkLead(lowerBtn, lowerKw) || checkLead(trimmed, kw)) {
					return btn;
				}
			}
		}
	}
	return std::nullopt;
}

// Pure, testable Finite State Machine for Guided @SpamBot Appeals with
// Human-in-the-Loop Captcha Handoff, 2-5s randomized Jitter, and 24h Cooldown Lock.
class SpamBotAppealCore final {
public:
	struct Config {
		int64_t minJitterMs = 2000;
		int64_t maxJitterMs = 5000;
		int64_t stepTimeoutMs = 30000;
		int64_t cooldownLockMs = 24LL * 60 * 60 * 1000; // 1 appeal per 24h per account
	};

	using JitterProvider = std::function<int64_t(int64_t minMs, int64_t maxMs)>;

	explicit SpamBotAppealCore(
		Config config = {},
		JitterProvider jitter = nullptr)
	: _config(config)
	, _jitter(jitter ? std::move(jitter) : [](int64_t mn, int64_t mx) {
		return mn + ((mx - mn) / 2);
	}) {
	}

	[[nodiscard]] const Config &config() const {
		return _config;
	}

	[[nodiscard]] AppealState stateFor(uint64_t accountId) const {
		const auto it = _accounts.find(accountId);
		return (it != _accounts.end()) ? it->second.state : AppealState::Idle;
	}

	[[nodiscard]] std::string captchaUrlFor(uint64_t accountId) const {
		const auto it = _accounts.find(accountId);
		return (it != _accounts.end()) ? it->second.captchaUrl : std::string{};
	}

	[[nodiscard]] std::string lastReasonFor(uint64_t accountId) const {
		const auto it = _accounts.find(accountId);
		return (it != _accounts.end()) ? it->second.lastReason : std::string{};
	}

	[[nodiscard]] int64_t cooldownRemainingMs(uint64_t accountId, int64_t nowMs) const {
		const auto it = _accounts.find(accountId);
		if (it == _accounts.end()) {
			return 0;
		}
		return std::max<int64_t>(0, it->second.cooldownUntilMs - nowMs);
	}

	[[nodiscard]] bool isActive(uint64_t accountId) const {
		const auto st = stateFor(accountId);
		return st == AppealState::Starting
			|| st == AppealState::WaitingReply
			|| st == AppealState::SelectingMistake
			|| st == AppealState::Confirming
			|| st == AppealState::Denying
			|| st == AppealState::AwaitingCaptchaUser
			|| st == AppealState::AwaitingAppealText;
	}

	void setLastAppealTimestampForRestore(uint64_t accountId, int64_t submittedAtMs) {
		if (accountId && submittedAtMs > 0) {
			_accounts[accountId].cooldownUntilMs = submittedAtMs + _config.cooldownLockMs;
		}
	}

	[[nodiscard]] AppealStepAction beginAppeal(
			uint64_t accountId,
			const std::string &appealText,
			int64_t nowMs) {
		if (!accountId) {
			return failAction(AppealState::Failed, "invalid_account");
		}
		auto trimmed = appealText;
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
			trimmed.erase(trimmed.begin());
		}
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
			trimmed.pop_back();
		}
		if (trimmed.empty()) {
			return failAction(AppealState::Failed, "empty_appeal_text");
		}
		auto &acc = _accounts[accountId];
		if (isActive(accountId)) {
			acc.lastReason = "appeal_already_in_progress";
			return failAction(acc.state, "appeal_already_in_progress");
		}
		if (nowMs < acc.cooldownUntilMs) {
			acc.state = AppealState::Failed;
			acc.lastReason = "cooldown_active";
			return failAction(AppealState::Failed, "cooldown_active");
		}

		acc.state = AppealState::Starting;
		acc.appealText = std::move(trimmed);
		acc.captchaUrl.clear();
		acc.lastReason.clear();
		acc.stepStartedMs = nowMs;
		acc.sentAppealText = false;
		acc.stepCount = 0;

		return AppealStepAction{
			.kind = AppealActionKind::SendText,
			.newState = AppealState::Starting,
			.textToSend = "/start",
			.delayMs = 0,
			.statusReason = "starting_spambot",
		};
	}

	[[nodiscard]] AppealStepAction onBotMessage(
			uint64_t accountId,
			const AppealBotMessage &msg,
			int64_t nowMs) {
		auto it = _accounts.find(accountId);
		if (it == _accounts.end() || !isActive(accountId)) {
			return {};
		}
		auto &acc = it->second;
		// CRITICAL: While paused for human Captcha completion, NEVER break out or
		// auto-send on arbitrary incoming messages — wait for explicit user Resume!
		if (acc.state == AppealState::AwaitingCaptchaUser) {
			acc.lastBotMessage = msg;
			if (const auto cap = ExtractVerificationUrl(msg)) {
				acc.captchaUrl = *cap;
			}
			return {};
		}
		acc.lastBotMessage = msg;
		acc.stepStartedMs = nowMs;

		// 1. PRIORITY: Human-in-the-Loop Captcha Handoff at ANY step (URL or text prompt).
		if (const auto captcha = ExtractVerificationUrl(msg)) {
			acc.state = AppealState::AwaitingCaptchaUser;
			acc.captchaUrl = *captcha;
			acc.lastReason = "captcha_required";
			return AppealStepAction{
				.kind = AppealActionKind::WaitForCaptchaUser,
				.newState = AppealState::AwaitingCaptchaUser,
				.captchaUrl = *captcha,
				.statusReason = "captcha_required",
			};
		}
		if (detail::ContainsAny(msg.text, {
				"complete the captcha",
				"solve the captcha",
				"verify you are human",
				"confirm you are human",
				"пройдите капчу",
				"подтвердите, что вы не робот",
				"أكمل التحقق",
				"كابتشا",
			})) {
			acc.state = AppealState::AwaitingCaptchaUser;
			acc.captchaUrl.clear();
			acc.lastReason = "captcha_required";
			return AppealStepAction{
				.kind = AppealActionKind::WaitForCaptchaUser,
				.newState = AppealState::AwaitingCaptchaUser,
				.statusReason = "captcha_required",
			};
		}

		// 2. Check final submission confirmation from @SpamBot.
		if (detail::ContainsAny(msg.text, {
				"successfully submitted",
				"has been submitted",
				"volunteers will check",
				"review your appeal",
				"thank you! your complaint",
				"успешно отправлена",
				"жалоба отправлена",
				"рассмотрим вашу",
				"تم إرسال",
				"سيقوم المتطوعون",
				"تم استلام طلبك",
			})) {
			acc.state = AppealState::Submitted;
			acc.captchaUrl.clear();
			acc.cooldownUntilMs = nowMs + _config.cooldownLockMs;
			acc.lastReason = "appeal_submitted";
			return AppealStepAction{
				.kind = AppealActionKind::CompleteSubmitted,
				.newState = AppealState::Submitted,
				.statusReason = "appeal_submitted",
			};
		}

		// 3. Account is already clean — no appeal needed.
		if (detail::ContainsAny(msg.text, {
				"good news, no limits",
				"free as a bird",
				"ваш аккаунт свободен",
				"никаких ограничений",
				"أخبار سارة",
				"حسابك حر",
			})) {
			acc.state = AppealState::Failed;
			acc.lastReason = "account_already_clean";
			return failAction(AppealState::Failed, "account_already_clean");
		}

		// 4. Bot says appeal already submitted / pending review.
		if (detail::ContainsAny(msg.text, {
				"already submitted",
				"already sent",
				"being reviewed",
				"уже отправили",
				"на рассмотрении",
				"أرسلت طلباً بالفعل",
				"قيد المراجعة",
			})) {
			acc.state = AppealState::Failed;
			acc.cooldownUntilMs = std::max(acc.cooldownUntilMs, nowMs + _config.cooldownLockMs);
			acc.lastReason = "appeal_already_pending";
			return failAction(AppealState::Failed, "appeal_already_pending");
		}

		// Guard against runaway loops.
		if (++acc.stepCount > 10) {
			acc.state = AppealState::Failed;
			acc.lastReason = "too_many_steps";
			return failAction(AppealState::Failed, "too_many_steps");
		}

		// 5. Dynamic reply button matching (EN / RU / AR).
		if (const auto btn = MatchReplyButton(msg.replyButtons, {
				"this is a mistake",
				"mistake",
				"это ошибка",
				"ошибка",
				"هذا خطأ",
				"خطأ",
			})) {
			acc.state = AppealState::SelectingMistake;
			return makeJitteredSend(AppealState::SelectingMistake, *btn, "selecting_mistake");
		}

		if (const auto btn = MatchReplyButton(msg.replyButtons, {
				"no! never did that",
				"never did that",
				"нет, ничего подобного",
				"ничего подобного",
				"لا، لم أفعل ذلك",
				"لم أفعل ذلك",
			})) {
			acc.state = AppealState::Denying;
			return makeJitteredSend(AppealState::Denying, *btn, "denying_violation");
		}

		if (const auto btn = MatchReplyButton(msg.replyButtons, {
				"yes",
				"да",
				"نعم",
			}, /*exactOrLeadingWord=*/true)) {
			acc.state = AppealState::Confirming;
			return makeJitteredSend(AppealState::Confirming, *btn, "confirming_appeal");
		}

		// 6. Check if bot is asking for the user's written explanation / appeal text.
		const auto asksForText = detail::ContainsAny(msg.text, {
			"tell me more",
			"details",
			"please write",
			"explain",
			"why do you think",
			"расскажите",
			"подробнее",
			"напишите",
			"объясните",
			"اشرح",
			"اكتب",
			"التفاصيل",
			"لماذا تعتقد",
		});
		if (asksForText && !acc.sentAppealText) {
			acc.state = AppealState::AwaitingAppealText;
			acc.sentAppealText = true;
			return makeJitteredSend(AppealState::AwaitingAppealText, acc.appealText, "sending_appeal_text");
		}

		// 7. Temporary restriction that does not offer an appeal button.
		if (msg.replyButtons.empty()
			|| MatchReplyButton(msg.replyButtons, { "ok", "ок", "حسناً", "حسنا" }, /*exactOrLeadingWord=*/true).has_value()) {
			if (detail::ContainsAny(msg.text, {
					"limited until",
					"automatically removed on",
					"будут сняты",
					"مقيّد حتى",
					"مقيد حتى",
				})) {
				acc.state = AppealState::Failed;
				acc.lastReason = "temp_limit_not_appealable";
				return failAction(AppealState::Failed, "temp_limit_not_appealable");
			}
		}

		// Unexpected reply format — fail safely rather than sending blind text.
		acc.state = AppealState::Failed;
		acc.lastReason = "unexpected_bot_reply";
		return failAction(AppealState::Failed, "unexpected_bot_reply");
	}

	// Called when user clicks "I Completed Captcha — Resume".
	// Re-evaluates latest bot message; only sends a button if @SpamBot actually provides one,
	// never blindly sends hardcoded English text.
	[[nodiscard]] AppealStepAction resumeAfterCaptcha(
			uint64_t accountId,
			const std::optional<AppealBotMessage> &latestMsg,
			int64_t nowMs) {
		auto it = _accounts.find(accountId);
		if (it == _accounts.end() || it->second.state != AppealState::AwaitingCaptchaUser) {
			return {};
		}
		auto &acc = it->second;
		acc.captchaUrl.clear();
		acc.stepStartedMs = nowMs;
		acc.state = AppealState::WaitingReply;

		if (latestMsg.has_value()) {
			if (!ExtractVerificationUrl(*latestMsg).has_value()) {
				if (const auto doneBtn = MatchReplyButton(latestMsg->replyButtons, {
						"done", "continue", "готово", "продолжить", "تم", "متابعة"
					}, /*exactOrLeadingWord=*/true)) {
					return makeJitteredSend(AppealState::WaitingReply, *doneBtn, "resuming_after_captcha");
				}
				return onBotMessage(accountId, *latestMsg, nowMs);
			}
		}
		acc.state = AppealState::Failed;
		acc.lastReason = "captcha_not_confirmed_yet";
		return failAction(AppealState::Failed, "captcha_not_confirmed_yet");
	}

	[[nodiscard]] AppealStepAction checkTimeout(uint64_t accountId, int64_t nowMs) {
		auto it = _accounts.find(accountId);
		if (it == _accounts.end() || !isActive(accountId)) {
			return {};
		}
		auto &acc = it->second;
		// NEVER timeout while waiting for human captcha completion.
		if (acc.state == AppealState::AwaitingCaptchaUser) {
			return {};
		}
		if ((nowMs - acc.stepStartedMs) >= _config.stepTimeoutMs) {
			acc.state = AppealState::Failed;
			acc.lastReason = "timeout";
			return failAction(AppealState::Failed, "timeout");
		}
		return {};
	}

	[[nodiscard]] AppealStepAction cancelAppeal(uint64_t accountId) {
		auto it = _accounts.find(accountId);
		if (it == _accounts.end()) {
			return {};
		}
		auto &acc = it->second;
		acc.state = AppealState::Cancelled;
		acc.captchaUrl.clear();
		acc.lastReason = "cancelled_by_user";
		return AppealStepAction{
			.kind = AppealActionKind::Cancel,
			.newState = AppealState::Cancelled,
			.statusReason = "cancelled_by_user",
		};
	}

	void clearAccount(uint64_t accountId) {
		_accounts.erase(accountId);
	}

private:
	struct AccountAppeal {
		AppealState state = AppealState::Idle;
		std::string appealText;
		std::string captchaUrl;
		std::string lastReason;
		AppealBotMessage lastBotMessage;
		int64_t stepStartedMs = 0;
		int64_t cooldownUntilMs = 0;
		bool sentAppealText = false;
		int stepCount = 0;
	};

	[[nodiscard]] AppealStepAction makeJitteredSend(
			AppealState nextState,
			const std::string &text,
			const std::string &reason) const {
		const auto raw = _jitter(_config.minJitterMs, _config.maxJitterMs);
		const auto clamped = std::clamp(raw, _config.minJitterMs, _config.maxJitterMs);
		return AppealStepAction{
			.kind = AppealActionKind::SendText,
			.newState = nextState,
			.textToSend = text,
			.delayMs = clamped,
			.statusReason = reason,
		};
	}

	[[nodiscard]] static AppealStepAction failAction(
			AppealState st,
			const std::string &reason) {
		return AppealStepAction{
			.kind = AppealActionKind::Fail,
			.newState = st,
			.statusReason = reason,
		};
	}

	Config _config;
	JitterProvider _jitter;
	std::unordered_map<uint64_t, AccountAppeal> _accounts;
};

} // namespace Ayu::AccountHealth
