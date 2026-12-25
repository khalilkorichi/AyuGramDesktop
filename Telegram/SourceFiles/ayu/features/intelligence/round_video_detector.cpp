// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/intelligence/round_video_detector.h"

#include "ayu/features/unified_settings/unified_feature_settings.h"
#include "ayu/features/unified_settings/unified_i18n.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"

#include "styles/style_layers.h"

#include <QtCore/QFile>

namespace Ayu::Intelligence {
namespace {

using Ayu::UnifiedI18n::Tr;

[[nodiscard]] RoundVideoLruCache::Key MakeKey(not_null<const HistoryItem*> item) {
	const auto edited = item->Get<HistoryMessageEdited>();
	return RoundVideoLruCache::Key{
		.accountId = item->history()->session().userId().bare,
		.peerId = item->history()->peer->id.value,
		.msgId = item->id.bare,
		.editDate = edited ? int64_t(edited->date) : 0,
	};
}

} // namespace

RoundVideoDetector &RoundVideoDetector::Instance() {
	static RoundVideoDetector instance;
	return instance;
}

QString RoundVideoDetector::fastBadgeForItem(not_null<const HistoryItem*> item) {
	if (!UnifiedSettings::Store::Instance().isRoundVideoDetectorEnabledFast()) {
		return QString();
	}
	const auto media = item->media();
	const auto doc = media ? media->document() : nullptr;
	if (!doc || !doc->isVideoMessage()) {
		return QString();
	}
	const auto key = MakeKey(item);
	if (const auto cached = _cache.get(key)) {
		return cached->confident ? QString::fromStdString(cached->badgeText) : QString();
	}
	const auto det = RoundVideoClientAnalyzer::DetectFastFromMetadata(
		doc->filename().toStdString(),
		doc->mimeString().toStdString(),
		doc->dimensions.width(),
		doc->dimensions.height());
	_cache.put(key, det);
	return det.confident ? QString::fromStdString(det.badgeText) : QString();
}

RoundVideoDetection RoundVideoDetector::inspectItemDeep(not_null<const HistoryItem*> item) {
	const auto media = item->media();
	const auto doc = media ? media->document() : nullptr;
	if (!doc || !doc->isVideoMessage()) {
		return {};
	}
	QByteArray header;
	QByteArray tail;
	const auto localPath = doc->filepath(true);
	if (!localPath.isEmpty()) {
		QFile f(localPath);
		if (f.open(QIODevice::ReadOnly)) {
			header = f.read(4096);
			const auto fileSize = f.size();
			if (fileSize > 4096) {
				const auto tailLen = std::min<qint64>(16384, fileSize - 4096);
				if (f.seek(fileSize - tailLen)) {
					tail = f.read(tailLen);
				}
			}
		}
	}
	const auto det = header.isEmpty()
		? RoundVideoClientAnalyzer::DetectFastFromMetadata(
			doc->filename().toStdString(),
			doc->mimeString().toStdString(),
			doc->dimensions.width(),
			doc->dimensions.height())
		: RoundVideoClientAnalyzer::DetectDeepFromMp4Header(
			doc->filename().toStdString(),
			doc->mimeString().toStdString(),
			std::string_view(header.constData(), header.size()),
			std::string_view(tail.constData(), tail.size()),
			doc->dimensions.width(),
			doc->dimensions.height());
	_cache.put(MakeKey(item), det);
	return det;
}

void RoundVideoDetector::showDetailsBox(
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	const auto det = inspectItemDeep(item);
	const auto media = item->media();
	const auto doc = media ? media->document() : nullptr;
	const auto fn = doc ? doc->filename() : QString();
	const auto mime = doc ? doc->mimeString() : QString();
	const auto dims = doc
		? u"%1x%2"_q.arg(doc->dimensions.width()).arg(doc->dimensions.height())
		: u"-"_q;
	const auto durSec = doc ? (doc->duration() / 1000) : 0;

	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Tr(
			u"Round Video Client Detector"_q,
			u"كاشف جهاز الفيديو الدائري"_q,
			u"Определитель клиента кружка"_q)));
		box->setWidth(st::boxWidth);

		const auto summary = Tr(
			u"Detected Platform: %1\nConfidence: %2\nHeuristic: %3\n\nTechnical Metadata:\n• Filename: %4\n• Dimensions: %5\n• MIME: %6\n• Duration: %7s\n• MP4 ftyp Brand: %8"_q,
			u"النظام/العميل المكتشف: %1\nمستوى الثقة: %2\nأساس التحليل: %3\n\nالتفاصيل الفنية:\n• اسم الملف: %4\n• الأبعاد: %5\n• النوع (MIME): %6\n• المدة: %7 ثانية\n• توقيع MP4 ftyp: %8"_q)
			.arg(QString::fromStdString(det.detailLabel))
			.arg(det.confident
				? Tr(u"High (Metadata/Header Match)"_q, u"مرتفع (تطابق بيانات/ترويسة)"_q)
				: Tr(u"Unknown (No reliable signature)"_q, u"غير معروف (لا يوجد توقيع موثوق)"_q))
			.arg(QString::fromStdString(det.reason))
			.arg(fn.isEmpty() ? u"(none)"_q : fn)
			.arg(dims)
			.arg(mime.isEmpty() ? u"-"_q : mime)
			.arg(durSec)
			.arg(det.ftypBrand.empty() ? u"(download video for header scan)"_q : QString::fromStdString(det.ftypBrand));

		const auto lbl = box->verticalLayout()->add(
			object_ptr<Ui::FlatLabel>(box, summary, st::boxLabel),
			QMargins(20, 10, 20, 14));
		lbl->setSelectable(true);

		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

void RoundVideoDetector::clearSession(uint64 accountId) {
	_cache.clearAccount(accountId);
}

} // namespace Ayu::Intelligence
