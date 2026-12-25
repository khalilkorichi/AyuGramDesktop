// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"

#include <functional>

class SchemaVersion {
public:
	int id = 0;
	int version = 0;

};

namespace AyuDatabase {

void initialize();

void addEditedMessage(const EditedMessage &message);
[[nodiscard]] std::vector<EditedMessage> getEditedMessages(
	ID userId,
	ID dialogId,
	ID messageId,
	ID minId,
	ID maxId,
	int totalLimit);
[[nodiscard]] bool hasRevisions(ID userId, ID dialogId, ID messageId);
void removeEditedMessage(ID fakeId);

void addDeletedMessage(const DeletedMessage &message);
[[nodiscard]] std::vector<DeletedMessage> getDeletedMessages(
	ID userId,
	ID dialogId,
	ID topicId,
	ID minId,
	ID maxId,
	int totalLimit,
	const std::string &searchQuery = std::string());
[[nodiscard]] bool hasDeletedMessages(ID userId, ID dialogId, ID topicId);
void removeDeletedMessage(ID userId, ID dialogId, ID messageId);
void clearDeletedMessages(ID userId, ID dialogId, ID topicId);

[[nodiscard]] std::vector<RegexFilter> getAllRegexFilters();
[[nodiscard]] RegexFilter getById(std::vector<char> id);
[[nodiscard]] std::vector<RegexFilter> getShared();
[[nodiscard]] std::vector<RegexFilter> getByDialogId(ID dialogId);
[[nodiscard]] std::vector<RegexFilterGlobalExclusion> getAllFiltersExclusions();
[[nodiscard]] std::vector<RegexFilter> getExcludedByDialogId(ID dialogId);

[[nodiscard]] int getCount();

void addRegexFilter(const RegexFilter &filter);
void addRegexExclusion(const RegexFilterGlobalExclusion &exclusion);

void updateRegexFilter(const RegexFilter &filter);

void deleteFilter(const std::vector<char> &id);
void deleteExclusionsByFilterId(const std::vector<char> &id);
void deleteExclusion(ID dialogId, std::vector<char> filterId);

void deleteAllFilters();
void deleteAllExclusions();

[[nodiscard]] bool hasFilters();
[[nodiscard]] bool hasPerDialogFilters();

void moveCurrentDatabase();

[[nodiscard]] std::vector<UnifiedChatEntry> getAllUnifiedChats();
void addUnifiedChat(const UnifiedChatEntry &entry);
void removeUnifiedChat(ID userId, ID peerId);
void updateUnifiedChatOrder(ID userId, ID peerId, int pinnedOrder);
void updateUnifiedChatColor(ID userId, ID peerId, int customColor);
void clearUnifiedChats();

[[nodiscard]] std::vector<UnifiedChatMeta> getAllUnifiedChatMeta();
void upsertUnifiedChatMeta(const UnifiedChatMeta &meta);
void removeUnifiedChatMeta(ID userId, ID peerId);

[[nodiscard]] bool hasBulkSentTo(ID accountUserId, ID targetUserId);
[[nodiscard]] std::vector<ID> getBulkSentTargets(ID accountUserId);
[[nodiscard]] int countBulkSentSince(ID accountUserId, int sinceUnixTime);
void addBulkSendLog(const BulkSendLog &entry);
void removeBulkSendLog(ID accountUserId, ID targetUserId);
void clearBulkSendLogs(ID accountUserId);

[[nodiscard]] std::vector<BulkSendRecord> getBulkSendRecords(
	ID accountUserId,
	int limit = 200);
void addBulkSendRecord(const BulkSendRecord &record);
void removeBulkSendRecord(ID accountUserId, ID targetUserId);
void clearBulkSendRecords(ID accountUserId);

[[nodiscard]] std::vector<AccountHealthCache> getAllAccountHealth();
void upsertAccountHealth(const AccountHealthCache &entry);

[[nodiscard]] std::vector<QuickReplySnippet> getAllQuickReplies();
void addQuickReply(const QuickReplySnippet &snippet);
void removeQuickReply(ID fakeId);

} // namespace AyuDatabase
