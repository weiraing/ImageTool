// EditPage 的实现分片 ④ —— 各工具的动作。异步重活（抹除 / 智能笔）统一走「QPointer 守卫 +
// QtConcurrent::run + invokeMethod(QueuedConnection)」；⚠️ 后台段一次都不许碰页面成员，落地段再判守卫。

#include "features/edit/ui/EditPageInternal.h"

#include "core/config/AppConfig.h"

#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>


using namespace editpage;

void EditPage::onRotate(int quarter)
{
    if (session_.isEmpty())
        return;
    edit::EditOp op;
    op.type = edit::EditOp::Type::Rotate;
    op.quarter = quarter;
    commit(op);
    // 旋转后画布尺寸变了，重新给一次裁剪框（口径同「初始取景」：整图居中 2/3）
    canvas_->setCropRect(initialCropRect());
    canvas_->fitView();
}
void EditPage::onFlip(bool horizontal)
{
    if (session_.isEmpty())
        return;
    edit::EditOp op;
    op.type = edit::EditOp::Type::Flip;
    op.horizontal = horizontal;
    commit(op);
    canvas_->setCropRect(initialCropRect());
}
void EditPage::onCropApply()
{
    if (session_.isEmpty())
        return;
    const QRect r = canvas_->cropRect().toRect().intersected(session_.image().rect());
    if (r.width() < 1 || r.height() < 1) {
        QMessageBox::information(this, tr("裁剪"), tr("裁剪框太小了，先拖出一个有效的范围。"));
        return;
    }
    edit::EditOp op;
    op.type = edit::EditOp::Type::Crop;
    op.cropRect = r;
    commit(op);
    canvas_->setCropRect(initialCropRect());
    canvas_->fitView();
}
void EditPage::onRemoveRun()
{
    if (session_.isEmpty() || busy_)
        return;
    if (canvas_->maskEmpty()) {
        QMessageBox::information(this, tr("抹除"),
                                 tr("还没有选区。先用画笔在要抹掉的地方涂一涂。"));
        return;
    }

    const QImage base = session_.image();
    const QImage mask = canvas_->mask().copy();
    algo::RemoveOptions opt;
    opt.mode = algo::RemoveMode(removeGroup_->checkedId());
    opt.dilate = removeDilate_->value();
    // ⚠️ 不开接缝羽化（kRemoveFeather = 0 硬切）：别凭观感把它改回 3。
    opt.feather = kRemoveFeather;
    opt.auxHole = auxHole_->isChecked();

    setBusy(true);
    const auto t0 = QDateTime::currentMSecsSinceEpoch();
    QPointer<EditPage> guard(this);
    const int gen = session_.generation();
    // 纯 CPU 重活必须扔线程池，否则大图上点「移除」界面就冻住。
    (void)QtConcurrent::run([guard, base, mask, opt, t0, gen] {
        const QImage out = algo::removeRegion(base, mask, opt);
        // 模型修补失败原因要在工作线程读（removeRegion 的错误串不跨线程同步）。
        const QString modelErr = algo::lastInpaintModelError();
        if (!guard)
            return;
        // 投递给 qApp 而不是 guard：QPointer 在判空之后、传参之前仍可能刚好析构，
        // post 给必死的接收者是 UB；qApp 与本页同线程，落地段开头那道守卫照样兜得住。
        QMetaObject::invokeMethod(qApp, [guard, out, mask, opt, t0, gen, modelErr] {
            if (!guard)
                return;
            guard->setBusy(false);
            if (guard->session_.generation() != gen)
                return;
            // AI 模型修补失败（缺模型/加载失败/推理出错）：原样返回，不压历史步骤。
            if (!modelErr.isEmpty()) {
                QMessageBox::warning(guard, tr("AI 抹除"),
                                     tr("模型修补没跑成：%1").arg(modelErr));
                return;
            }
            edit::EditOp op;
            op.type = edit::EditOp::Type::Remove;
            op.mask = mask;
            op.removeMode = opt.mode;
            op.removeDilate = opt.dilate;
            op.removeAuxHole = opt.auxHole;
            // ⚠️ 必须用 pushComputed 把后台刚算好的这张交进去；写成 push(op) 会丢掉 out、
            //    在 UI 线程从头再算一遍，界面正好冻在第二遍上（QTimer 都发不出 timeout）。
            guard->session_.pushComputed(op, out);
            guard->canvas_->clearMask();
            guard->refreshCanvas();
            guard->refreshHistoryState();
            guard->refreshRemoveEnabled();
            const qint64 ms = QDateTime::currentMSecsSinceEpoch() - t0;
            guard->canvasBar_->setInfo(tr("已抹除  ·  用时 %1 ms").arg(ms));
            guard->scheduleModelRelease();
        }, Qt::QueuedConnection);
    });
}

QString EditPage::samModelDir() const
{
    // 模型和超分那批住同一个 models/ 树（models/sam/），复用它的候选根目录。
    // SAM2 优先（sam2_encoder/sam2_decoder），MobileSAM（mobile_sam 两件）回落保底。
    const QStringList roots = superres::defaultModelRoots();
    for (const QString &r : roots) {
        const QString dir = r + QStringLiteral("/sam");
        if (QFileInfo::exists(dir + QStringLiteral("/mobile_sam.onnx"))
            && QFileInfo::exists(dir + QStringLiteral("/mobile_sam_preprocess.onnx")))
            return dir;
        if (QFileInfo::exists(dir + QStringLiteral("/sam2_encoder.onnx"))
            && QFileInfo::exists(dir + QStringLiteral("/sam2_decoder.onnx")))
            return dir;
    }
    return QString();
}
// 画布上点了一个提示点 → 异步跑一次分割，结果作为一步可撤销的「选择」。
// ⚠️ 引擎必须用 shared_ptr 捕获（页面可能先析构）；工作线程里一次都不碰页面成员，最多白算一次。
void EditPage::onSmartPromptChanged()
{
    if (session_.isEmpty() || moveMode())
        return;
    if (busy_) {
        QVector<QPoint> pts = canvas_->smartPoints();
        QVector<int> labs = canvas_->smartLabels();
        if (!pts.isEmpty()) {
            pts.removeLast();
            if (!labs.isEmpty())
                labs.removeLast();
            canvas_->setSmartPoints(pts, labs);
        }
        return;
    }

    const QVector<QPoint> pts = canvas_->smartPoints();
    const QVector<int> labels = canvas_->smartLabels();
    if (pts.isEmpty())
        return;

    const QString modelDir = samModelDir();
    if (modelDir.isEmpty()) {
        QMessageBox::warning(this, tr("智能笔"),
                             tr("找不到智能笔模型。\n\n"
                                "把 sam2_encoder.onnx 与 sam2_decoder.onnx（或 "
                                "mobile_sam.onnx 与 mobile_sam_preprocess.onnx）"
                                "放进 models/sam/ 再试。"));
        // 模型没装就别在画布上留十字了
        canvas_->clearSmartPoints();
        return;
    }
    if (!sam_)
        sam_ = std::make_shared<edit::SamEngine>();
    const std::shared_ptr<edit::SamEngine> engine = sam_;

    const QImage base = session_.image();
    setBusy(true);
    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
    QPointer<EditPage> guard(this);
    const int gen = session_.generation();

    (void)QtConcurrent::run([guard, engine, modelDir, base, pts, labels, t0, gen] {
        // 引擎第一次用才读模型，之后同一引擎复用；setImage 在同一张图上复用 embedding。
        QString why;
        if (!engine->ready() && !engine->load(modelDir))
            why = engine->error();
        if (why.isEmpty() && !engine->setImage(base))
            why = engine->error();
        QImage mask;
        if (why.isEmpty()) {
            mask = engine->segment(pts, labels);
            if (mask.isNull())
                why = engine->error();
        }
        if (!guard)
            return;
        // 投递给 qApp 而不是 guard（理由同 onRemoveRun）；结果属于旧文档就丢弃。
        QMetaObject::invokeMethod(qApp, [guard, mask, why, t0, gen] {
            if (!guard)
                return;
            guard->setBusy(false);
            const qint64 ms = QDateTime::currentMSecsSinceEpoch() - t0;
            if (guard->session_.generation() != gen)
                return;
            if (mask.isNull()) {
                guard->canvasBar_->setInfo(
                    QString::fromUtf8("智能笔没算出来：%1").arg(why));
                return;
            }
            guard->canvas_->setMask(mask);
            guard->pushSelectionStep();
            guard->refreshRemoveEnabled();
            guard->canvasBar_->setInfo(
                QString::fromUtf8("智能笔已圈出选区  ·  用时 %1 ms").arg(ms));
            guard->maybeAutoRemove();
        }, Qt::QueuedConnection);
    });
}
void EditPage::onFilterPreview()
{
    if (session_.isEmpty() || loading_)
        return;
    const QString id = filterCombo_->currentData().toString();
    const int intensity = filterIntensity_->value();

    if ((id.isEmpty() || id == QStringLiteral("none")) && !autoEnhance_->isChecked()) {
        clearFilterPreview();
        return;
    }

    // 全图逐像素链 0.1~2s 级：同步算 + 滑杆逐 tick 触发会冻住界面（四页里最后一处没后台的预览）。
    // 线程池计算 + 序号过期丢弃；连发由 wireSignals 的 150ms 防抖压住。
    ++filterPreviewSeq_;
    const quint64 seq = filterPreviewSeq_;
    const QImage base = session_.image();
    const bool autoOn = autoEnhance_->isChecked();
    const QPointer<EditPage> self(this);
    QThreadPool::globalInstance()->start([self, base, id, intensity, autoOn, seq] {
        QImage img = base;
        if (autoOn)
            img = algo::autoEnhance(img);
        if (!id.isEmpty() && id != QStringLiteral("none"))
            img = algo::applyFilter(img, id, intensity);
        // 投递给 qApp 而不是 self：QPointer 判空之后、传参之前对象仍可能刚好析构（DocCleanPage 同口径）。
        QMetaObject::invokeMethod(qApp, [self, seq, img] {
            if (!self || seq != self->filterPreviewSeq_)
                return;   // 迟到的结果：预览已被清掉或被更新的计算取代
            self->filterPreview_ = img;
            self->filterPreviewOn_ = true;
            self->canvas_->setImage(img);
            self->filterApply_->setEnabled(true);
        }, Qt::QueuedConnection);
    });
}
void EditPage::clearFilterPreview()
{
    ++filterPreviewSeq_;   // 在途的后台预览一并作废（含「本来就无预览」的调用，序号只增不减）
    if (!filterPreviewOn_ && filterPreview_.isNull())
        return;
    filterPreviewOn_ = false;
    filterPreview_ = QImage();
    canvas_->setImage(session_.image());
    if (filterApply_)
        filterApply_->setEnabled(!session_.isEmpty());
    refreshCanvas();
}
void EditPage::onFilterApply()
{
    // busy_ 防重入：改成后台跑之后事件循环不再被阻塞，原来的「同步执行天然原子」没了
    if (session_.isEmpty() || busy_)
        return;
    const QString id = filterCombo_->currentData().toString();
    const bool enhance = autoEnhance_->isChecked();
    const bool hasFilter = !id.isEmpty() && id != QStringLiteral("none");
    if (!enhance && !hasFilter) {
        QMessageBox::information(this, tr("滤镜"), tr("先选一个滤镜，或者勾上「自动优化」。"));
        return;
    }

    const int intensity = filterIntensity_->value();

    setBusy(true);
    const QImage base = session_.image();
    QPointer<EditPage> guard(this);
    // autoEnhance + applyFilter 是全图多趟卷积，大图要好几秒 → 必须扔线程池，
    // 期间用户打开/拖入另一张图就丢弃结果（与 onRemoveRun 同口径）。
    const int gen = session_.generation();
    (void)QtConcurrent::run([guard, base, enhance, hasFilter, id, intensity, gen] {
        QImage out;
        try {
            out = base;
            if (enhance)
                out = algo::autoEnhance(out);
            if (hasFilter)
                out = algo::applyFilter(out, id, intensity);
        } catch (...) {
            if (!guard)
                return;
            QMetaObject::invokeMethod(qApp, [guard] { guard->setBusy(false); });
            return;
        }
        if (!guard)
            return;
        // 投递给 qApp 而不是 guard：post 给必死的接收者是 UB（与 onRemoveRun 同口径）
        QMetaObject::invokeMethod(qApp, [guard, out, enhance, hasFilter, id, intensity, gen] {
            if (!guard)
                return;
            guard->setBusy(false);
            if (guard->session_.generation() != gen)
                return;
            // 结果交 pushComputed：会话把这张图折成结果补丁随身存档，撤销 / 重做只贴补丁、不重跑卷积。
            edit::EditOp op;
            op.type = edit::EditOp::Type::Filter;
            op.enhance = enhance;
            op.filterId = hasFilter ? id : QString();
            op.intensity = intensity;
            guard->session_.pushComputed(op, out);
            guard->filterPreviewOn_ = false;
            guard->filterPreview_ = QImage();
            guard->refreshCanvas();
            guard->refreshHistoryState();
        });
    });
}
void EditPage::onTextApply()
{
    if (session_.isEmpty())
        return;
    const QString text = textInput_->text();
    if (text.trimmed().isEmpty()) {
        QMessageBox::information(this, tr("文字"), tr("先输入要添加的文字。"));
        return;
    }
    const QRectF box = canvas_->textBox();
    if (box.isNull() || box.width() < 8 || box.height() < 8) {
        QMessageBox::information(this, tr("文字"),
                                 tr("先在画布上按住拖一个矩形，文字会填进这个矩形。"));
        return;
    }

    QImage overlay(session_.image().size(), QImage::Format_ARGB32);
    overlay.fill(Qt::transparent);

    QPainter p(&overlay);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    QFont f(textFont_->currentText());
    f.setPixelSize(textSize_->value());
    f.setBold(true);
    p.setFont(f);

    QColor color = textColorValue_;
    if (!color.isValid())
        color = Qt::black;

    const int flags = Qt::AlignCenter | Qt::TextWordWrap;
    QRectF drawRect = box;
    if (textShadow_->isChecked()) {
        p.setPen(QColor(0, 0, 0, 150));
        p.drawText(drawRect.translated(2, 2), flags, text);
    }
    p.setPen(color);
    p.drawText(drawRect, flags, text);
    p.end();

    edit::EditOp op;
    op.type = edit::EditOp::Type::Overlay;
    op.overlay = overlay;
    commit(op);
    canvas_->clearTextBox();
    textInfo_->setText(tr("已添加。要再来一段，再拖一个矩形就行。"));
}
void EditPage::onUndo()
{
    if (!session_.canUndo() || busy_)
        return;
    session_.undo();
    canvas_->setCropRect(initialCropRect());
    refreshCanvas();
    // ⚠️ 必须在 refreshCanvas 之后：setImage 会按尺寸差重置掩码。
    syncMaskFromSession();
    refreshHistoryState();
    refreshCropFields();
    refreshRemoveEnabled();
}
void EditPage::onRedo()
{
    if (!session_.canRedo() || busy_)
        return;
    session_.redo();
    canvas_->setCropRect(initialCropRect());
    refreshCanvas();
    syncMaskFromSession();
    refreshHistoryState();
    refreshCropFields();
    refreshRemoveEnabled();
}
void EditPage::onOpenClicked()
{
    // 打开目录口径：默认打开上次打开过的目录（app.ini 的 shell/openDir，与主窗口 Ctrl+O
    // 共用一份记忆）；没有记录（或已失效）退到当前图片目录，仍没有交给文件浏览器的默认位置。
    // 成功打开后回写，下次从这儿继续。
    const QSettings shell = appconfig::settings(QStringLiteral("app"));
    QString start = shell.value(QStringLiteral("shell/openDir")).toString();
    if (start.isEmpty() || !QDir(start).exists())
        start = curPath_.isEmpty() ? QString() : QFileInfo(curPath_).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("打开图片"), start, algo::supportedReadFilters().join(QStringLiteral(";;")));
    if (path.isEmpty())
        return;
    QSettings(appconfig::settings(QStringLiteral("app")))
        .setValue(QStringLiteral("shell/openDir"), QFileInfo(path).absolutePath());
    openImage(path);
}
void EditPage::onSaveClicked()
{
    // 一律走「另存为」：定位到当前图片所在文件夹、默认名「原名_edited.png」，
    // 由用户确认后才写盘。⚠️ 绝不直接覆盖原图。
    if (session_.isEmpty())
        return;
    onSaveAsClicked();
}
void EditPage::onSaveAsClicked()
{
    if (session_.isEmpty())
        return;
    // 「当前处理图片」= 打开时的那一张。`curPath_` **只在 openImage 里赋值**，另存为不改它。
    const QFileInfo src(curPath_);
    const QString dir = src.exists()
                            ? src.absolutePath()
                            : QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    const QString base = src.completeBaseName().isEmpty() ? QStringLiteral("edited")
                                                          : src.completeBaseName();
    const QString suggested = QDir(dir).filePath(base + QStringLiteral("_edited.png"));
    const QString path = QFileDialog::getSaveFileName(this, tr("另存为"), suggested,
                                                      tr("PNG 图片 (*.png)"));
    if (path.isEmpty())
        return;
    if (!algo::saveImage(session_.image(), path)) {
        QMessageBox::warning(this, tr("保存失败"), tr("写不进这个文件：\n%1").arg(path));
        return;
    }
    // 不写 curPath_、也不 refreshCanvas()：屏幕上的图没变，只是磁盘多了个副本。
    canvasBar_->setInfo(tr("已保存  ·  %1").arg(QFileInfo(path).fileName()));
}
void EditPage::onClearClicked()
{
    if (session_.isEmpty() || busy_)
        return;
    curPath_.clear();
    // 清空 = 空基础图：ops_ / 选区一并丢，generation +1 → 后台异步结果落点自动作废。
    // 原图文件与已另存的副本都不动；换图入口 = 空态点画布 / 直接拖图进窗口。
    session_.setBaseImage(QImage());
    filterPreviewOn_ = false;
    filterPreview_ = QImage();
    canvas_->clearTextBox();
    canvas_->setCropRect(QRectF());
    refreshCanvas();          // setImage(空图)：掩码随尺寸清空、空态块亮起、信息条回空态提示
    refreshHistoryState();
    refreshCropFields();
    refreshRemoveEnabled();
}
