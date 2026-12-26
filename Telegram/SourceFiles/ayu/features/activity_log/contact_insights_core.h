// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/activity_log/activity_log_core.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Ayu::ActivityLog {

struct ContactInsightsSummary {
	std::array<int, 24> hourlyCounts{};
	int peakHour = -1;
	int peakHourCount = 0;
	int totalEvents = 0;
	int onlineCountToday = 0;
	int completedSessions = 0;
	int64_t avgSessionSec = 0;
	int64_t maxSessionSec = 0;
};

[[nodiscard]] inline const char *EventTypeCodeName(EventType t) noexcept {
	switch (t) {
	case EventType::Online: return "online";
	case EventType::Offline: return "offline";
	case EventType::TypingDm: return "typing_dm";
	case EventType::TypingGroup: return "typing_group";
	case EventType::NameChange: return "name_change";
	case EventType::UsernameChange: return "username_change";
	case EventType::PhotoChange: return "photo_change";
	case EventType::GroupMessage: return "group_message";
	case EventType::GroupJoinLeave: return "group_join_leave";
	}
	return "unknown";
}

// Pure O(N) analytics over a contact's recorded events.
// `tzOffsetSec`: local timezone offset from UTC in seconds (e.g., +3600 for UTC+1).
// `todayStartMs`: Unix epoch milliseconds of local 00:00:00 today.
[[nodiscard]] inline ContactInsightsSummary ComputeContactInsights(
		const std::vector<ContactActivityRecord> &records,
		int64_t todayStartMs,
		int tzOffsetSec = 0) noexcept {
	ContactInsightsSummary out;
	int64_t totalSessionSec = 0;

	for (const auto &r : records) {
		if (r.timestampMs <= 0) {
			continue;
		}
		++out.totalEvents;

		const auto localSec = (r.timestampMs / 1000LL) + static_cast<int64_t>(tzOffsetSec);
		auto secOfDay = localSec % 86400LL;
		if (secOfDay < 0) {
			secOfDay += 86400LL;
		}
		const auto hour = static_cast<std::size_t>(secOfDay / 3600LL);
		if (hour < 24) {
			++out.hourlyCounts[hour];
		}

		if (r.type == EventType::Online && r.timestampMs >= todayStartMs) {
			++out.onlineCountToday;
		}
		if (r.type == EventType::Offline && r.durationSec > 0) {
			++out.completedSessions;
			totalSessionSec += r.durationSec;
			if (r.durationSec > out.maxSessionSec) {
				out.maxSessionSec = r.durationSec;
			}
		}
	}

	if (out.completedSessions > 0) {
		out.avgSessionSec = totalSessionSec / static_cast<int64_t>(out.completedSessions);
	}
	for (int h = 0; h < 24; ++h) {
		if (out.hourlyCounts[static_cast<std::size_t>(h)] > out.peakHourCount) {
			out.peakHourCount = out.hourlyCounts[static_cast<std::size_t>(h)];
			out.peakHour = h;
		}
	}
	return out;
}

// RFC 4180 CSV escaping with strict Spreadsheet Formula Injection protection (OWASP).
// Leading '=', '+', '-', '@', '\t', or '\r' are neutralized with a leading apostrophe.
[[nodiscard]] inline std::string FormatCsvField(std::string_view raw) {
	std::string value(raw);
	if (!value.empty()) {
		const auto c = value[0];
		if (c == '=' || c == '+' || c == '-' || c == '@' || c == '\t' || c == '\r') {
			value.insert(value.begin(), '\'');
		}
	}
	auto needsQuotes = false;
	for (const auto c : value) {
		if (c == ',' || c == '"' || c == '\n' || c == '\r') {
			needsQuotes = true;
			break;
		}
	}
	if (!needsQuotes) {
		return value;
	}
	std::string out;
	out.reserve(value.size() + 4);
	out.push_back('"');
	for (const auto c : value) {
		if (c == '"') {
			out.push_back('"');
		}
		out.push_back(c);
	}
	out.push_back('"');
	return out;
}

[[nodiscard]] inline std::string FormatEventsAsCsv(
		const std::vector<ContactActivityRecord> &records) {
	std::string out;
	out.reserve(160 + records.size() * 96);
	out += "id,timestamp_ms,account_id,target_user_id,event_type,action_subtype,"
		"chat_id,chat_title,message_id,topic_id,old_value,new_value,duration_sec\n";
	for (const auto &r : records) {
		out += std::to_string(r.id);
		out.push_back(',');
		out += std::to_string(r.timestampMs);
		out.push_back(',');
		out += std::to_string(r.accountId);
		out.push_back(',');
		out += std::to_string(r.targetUserId);
		out.push_back(',');
		out += EventTypeCodeName(r.type);
		out.push_back(',');
		out += FormatCsvField(r.actionSubtype);
		out.push_back(',');
		out += std::to_string(r.chatId);
		out.push_back(',');
		out += FormatCsvField(r.chatTitle);
		out.push_back(',');
		out += std::to_string(r.messageId);
		out.push_back(',');
		out += std::to_string(r.topicId);
		out.push_back(',');
		out += FormatCsvField(r.oldValue);
		out.push_back(',');
		out += FormatCsvField(r.newValue);
		out.push_back(',');
		out += std::to_string(r.durationSec);
		out.push_back('\n');
	}
	return out;
}

[[nodiscard]] inline std::string EscapeJsonString(std::string_view raw) {
	static constexpr char kHex[] = "0123456789abcdef";
	std::string out;
	out.reserve(raw.size() + 8);
	for (const auto ch : raw) {
		const auto u = static_cast<unsigned char>(ch);
		switch (ch) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\b': out += "\\b"; break;
		case '\f': out += "\\f"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (u < 0x20) {
				out += "\\u00";
				out.push_back(kHex[(u >> 4) & 0xF]);
				out.push_back(kHex[u & 0xF]);
			} else {
				out.push_back(ch);
			}
			break;
		}
	}
	return out;
}

[[nodiscard]] inline std::string FormatEventsAsJson(
		const std::vector<ContactActivityRecord> &records) {
	std::string out;
	out.reserve(64 + records.size() * 200);
	out += "[\n";
	for (std::size_t i = 0; i < records.size(); ++i) {
		const auto &r = records[i];
		out += "  {";
		out += "\"id\":" + std::to_string(r.id) + ",";
		out += "\"timestamp_ms\":" + std::to_string(r.timestampMs) + ",";
		out += "\"account_id\":" + std::to_string(r.accountId) + ",";
		out += "\"target_user_id\":" + std::to_string(r.targetUserId) + ",";
		out += "\"event_type\":\"" + std::string(EventTypeCodeName(r.type)) + "\",";
		out += "\"action_subtype\":\"" + EscapeJsonString(r.actionSubtype) + "\",";
		out += "\"chat_id\":" + std::to_string(r.chatId) + ",";
		out += "\"chat_title\":\"" + EscapeJsonString(r.chatTitle) + "\",";
		out += "\"message_id\":" + std::to_string(r.messageId) + ",";
		out += "\"topic_id\":" + std::to_string(r.topicId) + ",";
		out += "\"old_value\":\"" + EscapeJsonString(r.oldValue) + "\",";
		out += "\"new_value\":\"" + EscapeJsonString(r.newValue) + "\",";
		out += "\"duration_sec\":" + std::to_string(r.durationSec);
		out += (i + 1 < records.size()) ? "},\n" : "}\n";
	}
	out += "]\n";
	return out;
}

} // namespace Ayu::ActivityLog
