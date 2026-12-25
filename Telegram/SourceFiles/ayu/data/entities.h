// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

using ID = long long;

class AyuMessageBase {
public:
	ID fakeId = 0;
	ID userId = 0;
	ID dialogId = 0;
	ID groupedId = 0;
	ID peerId = 0;
	ID fromId = 0;
	ID topicId = 0;
	int messageId = 0;
	int date = 0;
	int flags = 0;
	int editDate = 0;
	int views = 0;
	int fwdFlags = 0;
	ID fwdFromId = 0;
	std::string fwdName;
	int fwdDate = 0;
	std::string fwdPostAuthor;
	std::string postAuthor;
	int replyFlags = 0;
	int replyMessageId = 0;
	ID replyPeerId = 0;
	int replyTopId = 0;
	bool replyForumTopic = false;
	std::vector<char> replySerialized;
	std::vector<char> replyMarkupSerialized;
	int entityCreateDate = 0;
	std::string text;
	std::vector<char> textEntities;
	std::string mediaPath;
	std::string hqThumbPath;
	int documentType = 0;
	std::vector<char> documentSerialized;
	std::vector<char> thumbsSerialized;
	std::vector<char> documentAttributesSerialized;
	std::string mimeType;

};

class DeletedMessage : public AyuMessageBase {
};

class EditedMessage : public AyuMessageBase {
};

class DeletedDialog {
public:
	ID fakeId = 0;
	ID userId = 0;
	ID dialogId = 0;
	ID peerId = 0;
	std::unique_ptr<int> folderId; // nullable
	int topMessage = 0;
	int lastMessageDate = 0;
	int flags = 0;
	int entityCreateDate = 0;

};

class RegexFilter {
public:
	std::vector<char> id;
	std::string text;
	bool enabled = false;
	bool reversed = false;
	bool caseInsensitive = false;
	std::optional<ID> dialogId; // nullable

	bool operator==(const RegexFilter &other) const {
		return id == other.id
			&& text == other.text
			&& caseInsensitive == other.caseInsensitive
			&& reversed == other.reversed
			&& dialogId == other.dialogId
			&& enabled == other.enabled;
	}

};

class RegexFilterGlobalExclusion {
public:
	ID fakeId = 0;
	ID dialogId = 0;
	std::vector<char> filterId;

	bool operator==(const RegexFilterGlobalExclusion &other) const {
		return dialogId == other.dialogId && filterId == other.filterId;
	}

};

class SpyMessageRead {
public:
	ID fakeId = 0;
	ID userId = 0;
	ID dialogId = 0;
	int messageId = 0;
	int entityCreateDate = 0;

};

class SpyMessageContentsRead {
public:
	ID fakeId = 0;
	ID userId = 0;
	ID dialogId = 0;
	int messageId = 0;
	int entityCreateDate = 0;

};

class UnifiedChatEntry {
public:
	ID fakeId = 0;
	ID userId = 0;
	ID peerId = 0;
	int pinnedOrder = 0;
	int customColor = -1;
	int entityCreateDate = 0;

};

class UnifiedChatMeta {
public:
	ID fakeId = 0;
	ID userId = 0;
	ID peerId = 0;
	std::string category;
	std::string crmTag;
	std::string crmNote;
	int crmColor = -1;
	bool pinned = false;

};

class BulkSendLog {
public:
	ID fakeId = 0;
	ID accountUserId = 0;
	ID targetUserId = 0;
	int sentDate = 0;

};

class QuickReplySnippet {
public:
	ID fakeId = 0;
	std::string shortcut;
	std::string title;
	std::string text;

};

class AccountHealthCache {
public:
	ID userId = 0;
	int status = 0;
	std::string summary;
	std::string rawReply;
	int checkedAt = 0;

};

class BulkSendRecord {
public:
	ID fakeId = 0;
	ID accountUserId = 0;
	ID targetUserId = 0;
	std::string targetName;
	std::string targetUsername;
	std::string status;
	std::string detail;
	int sentDate = 0;

};
