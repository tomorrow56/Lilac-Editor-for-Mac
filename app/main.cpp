#include "document.hpp"
#include "edit_macro.hpp"
#include <QtGlobal>

#ifdef Q_OS_MAC
#include "mac_function_keys.hpp"
#include "mac_writing_tools.hpp"

bool SetMacApplicationIcon();
void ShowMacAboutPanel(const QString& version);
bool MacAboutMenuIsFirst(const QString& title);
#endif

#include <QApplication>
#include <QAction>
#include <QBuffer>
#include <QClipboard>
#include <QCommandLineParser>
#include <QHeaderView>
#include <QListWidget>
#include <QTableWidget>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSettings>
#include <QStatusBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QSyntaxHighlighter>
#include <QTabBar>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QScrollBar>
#include <QToolBar>
#include <QInputDialog>
#include <QVariantMap>
#include <QTextLayout>
#include <QCloseEvent>
#include <QColorDialog>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QMenu>
#include <QMimeData>
#include <QElapsedTimer>
#include <QCheckBox>
#include <QDialog>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QProgressDialog>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QKeySequence>
#include <QInputMethodEvent>
#include <QImage>
#include <QMainWindow>
#include <QActionGroup>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QComboBox>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QTextBlock>
#include <QTextBoundaryFinder>
#include <QTextBrowser>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QTranslator>

#include <iconv.h>

#include <algorithm>
#include <cmath>
#include <array>
#include <cerrno>
#include <limits>
#include <optional>
#include <exception>
#include <functional>
#include <memory>
#include <utility>

namespace {
#ifdef Q_OS_MAC
class MacMenuTranslator : public QTranslator {
public:
    bool japanese = false;
    bool isEmpty() const override { return false; }

    QString translate(const char* context, const char* source, const char*, int) const override
    {
        if (japanese && QByteArrayView(source) == "About %1" &&
            (QByteArrayView(context) == "QMenuBar" || QByteArrayView(context) == "MAC_APPLICATION_MENU"))
            return QStringLiteral("%1について");
        return {};
    }
};
#endif

class FileOpenApplication : public QApplication {
public:
    FileOpenApplication(int& argc, char** argv) : QApplication(argc, argv)
    {
        openTimer_.setSingleShot(true);
        connect(&openTimer_, &QTimer::timeout, this, [this] {
            if (activeModalWidget()) {
                openTimer_.start(100);
                return;
            }
            openFiles_(std::exchange(pendingFiles_, {}));
        });
    }

    void OpenFilesWith(std::function<void(const QStringList&)> handler)
    {
        openFiles_ = std::move(handler);
        ScheduleOpen();
    }

protected:
    bool event(QEvent* event) override
    {
        if (event->type() != QEvent::FileOpen)
            return QApplication::event(event);
        const auto* request = static_cast<QFileOpenEvent*>(event);
        if (!request->file().isEmpty() && (request->url().isEmpty() || request->url().isLocalFile())) {
            pendingFiles_.append(request->file());
            ScheduleOpen();
        }
        return true;
    }

private:
    void ScheduleOpen()
    {
        if (openFiles_ && !pendingFiles_.isEmpty() && !openTimer_.isActive())
            openTimer_.start(0);
    }

    QStringList pendingFiles_;
    std::function<void(const QStringList&)> openFiles_;
    QTimer openTimer_;
};

enum class Encoding { Utf8, Cp932 };

QString EncodingLabel(Encoding encoding)
{
    return encoding == Encoding::Cp932 ? QStringLiteral("拡張Shift-JIS") : QStringLiteral("UTF-8");
}

std::optional<QByteArray> Transcode(QByteArrayView input, const char* from, const char* to)
{
    if (input.size() > (std::numeric_limits<qsizetype>::max() - 4) / 4)
        return std::nullopt;
    QByteArray output(input.size() * 4 + 4, Qt::Uninitialized);
    const auto converter = iconv_open(to, from);
    if (converter == reinterpret_cast<iconv_t>(-1))
        return std::nullopt;
    auto* source = const_cast<char*>(input.data());
    std::size_t remaining = input.size();
    auto* target = output.data();
    std::size_t available = output.size();
    const auto result = iconv(converter, &source, &remaining, &target, &available);
    iconv_close(converter);
    if (result != 0 || remaining)
        return std::nullopt;
    output.resize(output.size() - available);
    return output;
}

struct GrepHit {
    QString path;
    int line;
    Encoding encoding;
};

std::optional<QString> ReadGrepText(const QString& path, Encoding* encoding = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const auto bytes = file.readAll();
    if (file.error() != QFileDevice::NoError || bytes.contains('\0'))
        return std::nullopt;
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = decoder(bytes);
    if (!decoder.hasError()) {
        if (encoding)
            *encoding = Encoding::Utf8;
        return text;
    }
    if (bytes.startsWith("\xef\xbb\xbf"))
        return std::nullopt;
    const auto utf8 = Transcode(bytes, "CP932", "UTF-8");
    if (!utf8)
        return std::nullopt;
    if (encoding)
        *encoding = Encoding::Cp932;
    return QString::fromUtf8(*utf8);
}

QString GrepDisplayLine(QString text)
{
    return text.replace(u'\n', QStringLiteral("\\n")).replace(u'\r', QStringLiteral("\\r"))
        .replace(QChar::ParagraphSeparator, QStringLiteral("\\u2029"))
        .replace(QChar::LineSeparator, QStringLiteral("\\u2028"));
}

QRegularExpression CompileSearchExpression(const QString& pattern, Qt::CaseSensitivity sensitivity)
{
    QRegularExpression::PatternOptions options =
        QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption;
    if (sensitivity == Qt::CaseInsensitive)
        options |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(pattern, options);
}

QString ExpandSearchReplacement(QStringView replacement, const QRegularExpressionMatch& match)
{
    QString text;
    for (qsizetype i = 0; i < replacement.size(); ++i) {
        const auto token = replacement[i];
        if (token == u'$' && i + 1 < replacement.size() && replacement[i + 1].isDigit()) {
            const auto start = i + 1;
            while (i + 1 < replacement.size() && replacement[i + 1].unicode() >= '0' &&
                   replacement[i + 1].unicode() <= '9')
                ++i;
            if (i >= start) {
                bool valid = false;
                const auto group = replacement.sliced(start, i - start + 1).toInt(&valid);
                if (valid && group <= match.lastCapturedIndex())
                    text += match.captured(group);
                continue;
            }
        } else if (token == u'\\' && i + 1 < replacement.size()) {
            const auto next = replacement[i + 1];
            if (next == u'r' || next == u'n') {
                ++i;
                if (next == u'r' && replacement.sliced(i + 1).startsWith(u"\\n"))
                    i += 2;
                text += u'\n';
                continue;
            }
            if (next == u't' || next == u'\\' || next == u'$') {
                ++i;
                text += next == u't' ? QChar(u'\t') : next;
                continue;
            }
        }
        text += token;
    }
    return text;
}

QString GrepLines(QStringView text, const QString& path, const QString& term,
                  QList<GrepHit>* hits = nullptr, Encoding encoding = Encoding::Utf8,
                  const QRegularExpression* expression = nullptr, Qt::CaseSensitivity sensitivity = Qt::CaseSensitive)
{
    QString results;
    qsizetype start = 0;
    int lineNumber = 1;
    while (start < text.size()) {
        auto end = start;
        while (end < text.size() && text[end] != u'\r' && text[end] != u'\n')
            ++end;
        const auto line = text.sliced(start, end - start);
        if (expression ? expression->matchView(line).hasMatch() : line.contains(term, sensitivity)) {
            if (hits)
                hits->append({path, lineNumber, encoding});
            results += GrepDisplayLine(path) + QLatin1Char(':') + QString::number(lineNumber) + QStringLiteral(": ");
            results += GrepDisplayLine(line.toString());
            results += QLatin1Char('\n');
        }
        start = end + 1;
        if (start < text.size() && text[end] == u'\r' && text[start] == u'\n')
            ++start;
        ++lineNumber;
    }
    return results;
}

class LineNumberArea : public QWidget {
public:
    LineNumberArea(QWidget* editor, std::function<void(const QRect&)> paint)
        : QWidget(editor), paint_(std::move(paint)) {}

protected:
    void paintEvent(QPaintEvent* event) override { paint_(event->rect()); }

private:
    std::function<void(const QRect&)> paint_;
};

struct Rectangle {
    int firstLine;
    int lastLine;
    int left;
    int right;
};

enum SyntaxToken { Keyword, Number, String, Comment, TokenCount };
using SyntaxColors = std::array<QColor, TokenCount>;
constexpr std::array<const char*, TokenCount> syntaxColorKeys{
    "syntax/keyword", "syntax/number", "syntax/string", "syntax/comment"
};

QColor DefaultSyntaxColor(int token)
{
    static const SyntaxColors light{QColor("#274d8c"), QColor("#754290"), QColor("#9a392d"), QColor("#436e43")};
    static const SyntaxColors dark{QColor("#aeccff"), QColor("#d7aafa"), QColor("#f1b990"), QColor("#8fbd8c")};
    return (QApplication::palette().color(QPalette::Base).lightness() < 128 ? dark : light).at(token);
}


QJsonObject SyntaxDefinitions()
{
    static const auto definitions = [] {
        QFile file(QStringLiteral(":/app/syntax_rules.json"));
        if (!file.open(QIODevice::ReadOnly))
            return QJsonObject();
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    return definitions;
}

class ExtensionHighlighter : public QSyntaxHighlighter {
public:
    ExtensionHighlighter(QTextDocument* document, const QString& path, const SyntaxColors& colors = {}) : QSyntaxHighlighter(document), colors_(colors)
    {
        const auto definitions = SyntaxDefinitions();
        const auto extension = QStringLiteral(".") + QFileInfo(path).suffix().toLower();
        const auto language = definitions.value("extensions").toObject().value(extension).toString();
        const auto profile = definitions.value("languages").toObject().value(language).toObject();
        for (const auto value : profile.value("rules").toArray()) {
            const auto rule = value.toObject();
            rules_.append({QRegularExpression(rule.value("pattern").toString()), Format(rule)});
        }
        const auto multi = profile.value("multi").toObject();
        start_ = QRegularExpression(multi.value("start").toString());
        end_ = QRegularExpression(multi.value("end").toString());
        multiFormat_ = Format(multi);
        multiline_ = !multi.isEmpty();
    }

protected:
    void highlightBlock(const QString& text) override
    {
        for (const auto& rule : rules_) {
            auto matches = rule.first.globalMatch(text);
            while (matches.hasNext()) {
                const auto match = matches.next();
                setFormat(match.capturedStart(), match.capturedLength(), rule.second);
            }
        }
        setCurrentBlockState(0);
        if (!multiline_)
            return;
        qsizetype offset = previousBlockState() == 1 ? 0 : start_.match(text).capturedStart();
        while (offset >= 0) {
            const auto opening = start_.match(text, offset);
            const auto scan = previousBlockState() == 1 && offset == 0 ? offset :
                offset + std::max<qsizetype>(1, opening.capturedLength());
            const auto closing = end_.match(text, scan);
            if (!closing.hasMatch()) {
                setFormat(offset, text.size() - offset, multiFormat_);
                setCurrentBlockState(1);
                break;
            }
            setFormat(offset, closing.capturedEnd() - offset, multiFormat_);
            offset = start_.match(text, closing.capturedEnd()).capturedStart();
        }
    }

private:
    QTextCharFormat Format(const QJsonObject& object) const
    {
        QTextCharFormat format;
        const auto original = object.value("color").toString();
        int kind = Keyword;
        if (object.value("italic").toBool() && original == QStringLiteral("#3f7f5f"))
            kind = Comment;
        else if (original == QStringLiteral("#1c00cf"))
            kind = Number;
        else if (original == QStringLiteral("#2a00ff") || original == QStringLiteral("#c7254e"))
            kind = String;
        format.setForeground(colors_[kind].isValid() ? colors_[kind] : QColor(original));
        if (object.value("bold").toBool())
            format.setFontWeight(QFont::Bold);
        format.setFontItalic(object.value("italic").toBool());
        return format;
    }
    SyntaxColors colors_;
    QList<QPair<QRegularExpression, QTextCharFormat>> rules_;
    bool multiline_ = false;
    QRegularExpression start_, end_;
    QTextCharFormat multiFormat_;
};

class SourceHighlighter : public QSyntaxHighlighter {
public:
    SourceHighlighter(QTextDocument* parent, const SyntaxColors& colors)
        : QSyntaxHighlighter(parent), colors_(colors) {}

    void SetColors(const SyntaxColors& colors)
    {
        colors_ = colors;
        rehighlight();
    }

protected:
    void highlightBlock(const QString& text) override
    {
        static const QRegularExpression tokens(
            QStringLiteral(R"rx(//.*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\b(?:[0-9]+|auto|bool|break|case|char|class|const|constexpr|continue|else|enum|false|for|if|int|namespace|nullptr|private|public|return|static|struct|switch|template|true|using|void|while)\b)rx"));
        auto matches = tokens.globalMatch(text);
        while (matches.hasNext()) {
            const auto match = matches.next();
            const auto token = match.capturedView();
            int kind = Keyword;
            if (token.startsWith(u'/'))
                kind = Comment;
            else if (token.startsWith(u'"') || token.startsWith(u'\''))
                kind = String;
            else if (!token.isEmpty() && token.front().isDigit())
                kind = Number;
            const auto& color = colors_.at(kind);
            setFormat(match.capturedStart(), match.capturedLength(),
                      color.isValid() ? color : DefaultSyntaxColor(kind));
        }
    }

private:
    SyntaxColors colors_;
};

class Editor : public QPlainTextEdit {
public:
    using ConfirmEncodingLoss = std::function<bool()>;

    Editor()
    {
        setUndoRedoEnabled(false);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        setTabStopDistance(QFontMetricsF(font()).horizontalAdvance(u' ') * 4);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { ResizeGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
            if (dy)
                gutter_.scroll(0, dy);
            else
                gutter_.update(0, rect.y(), gutter_.width(), rect.height());
            if (rect.contains(viewport()->rect()))
                ResizeGutter();
        });
        connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { ruler_.update(); });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
            ruler_.update();
            viewport()->update();
        });
        ResizeGutter();
        connect(document(), &QTextDocument::contentsChange, this,
                [this](int offset, int removed, int added) {
            if (restoring_)
                return;
            const int before = static_cast<int>(model_.Text().size());
            const int after = document()->characterCount() - 1;
            offset = std::clamp(offset, 0, std::min(before, after));
            removed = std::min(removed, before - offset);
            added = std::min(added, after - offset);

            QTextCursor range(document());
            range.setPosition(offset);
            range.setPosition(offset + added, QTextCursor::KeepAnchor);
            const auto inserted = range.selectedText()
                .replace(QChar::ParagraphSeparator, QLatin1Char('\n')).toStdU16String();
            try {
                if (model_.Replace(offset, removed, inserted)) {
                    grepNavigation_ = {};
                    zeroSearchPosition_ = -1;
                    if (recordingOrigin_)
                        recording_.edits.push_back({offset - *recordingOrigin_, static_cast<std::size_t>(removed), inserted});
                }
            } catch (const std::exception&) {
                RestoreModel();
                return;
            }
            document()->setModified(Modified());
        });
    }

    ~Editor() override
    {
        const QSignalBlocker blocker(document());
        highlighter_.reset();
        extensionHighlighter_.reset();
    }

    void UndoEdit()
    {
        if (recordingOrigin_)
            return;
        ClearMouseRectangle();
        if (model_.Undo())
            RestoreModel();
    }

    void RedoEdit()
    {
        if (recordingOrigin_)
            return;
        ClearMouseRectangle();
        if (model_.Redo())
            RestoreModel();
    }

    void BeginMacro()
    {
        recording_ = {};
        recordingOrigin_ = textCursor().position();
    }

    sakura::EditMacro EndMacro()
    {
        recording_.finalCaret = textCursor().position() - *recordingOrigin_;
        recordingOrigin_.reset();
        return std::move(recording_);
    }

    bool PlayMacro(const sakura::EditMacro& macro)
    {
        if (recordingOrigin_)
            return false;
        const auto patch = sakura::PlanMacro(model_.Text(), textCursor().position(), macro);
        if (!patch || patch->caret > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            return false;
        ClearMouseRectangle();
        if (model_.Replace(patch->offset, patch->removed, patch->inserted))
            RestoreModel();
        auto caret = textCursor();
        caret.setPosition(static_cast<int>(patch->caret));
        setTextCursor(caret);
        ensureCursorVisible();
        return true;
    }

    void SetEditorMetrics(int pointSize, int tabColumns)
    {
        auto editorFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        editorFont.setPointSize(pointSize);
        setFont(editorFont);
        setTabStopDistance(QFontMetricsF(editorFont).horizontalAdvance(u' ') * tabColumns);
        ResizeGutter();
        gutter_.update();
    }

    void SetWrap(bool enabled)
    {
        setWordWrapMode(QTextOption::WrapAnywhere);
        setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        gutter_.update();
    }

    bool IsWrapped() const { return lineWrapMode() == QPlainTextEdit::WidgetWidth; }

    void SetRectangleMode(bool enabled)
    {
        rectangleMode_ = enabled;
        if (!enabled)
            ClearMouseRectangle();
        viewport()->setCursor(enabled ? Qt::CrossCursor : Qt::IBeamCursor);
    }

    bool RectangleMode() const { return rectangleMode_; }

    std::optional<Rectangle> DragRectangle() const { return mouseRectangle_; }

    void selectAll()
    {
        ClearMouseRectangle();
        QPlainTextEdit::selectAll();
    }

#ifdef Q_OS_MAC
    void ShowWritingTools(bool japanese)
    {
        auto cursor = textCursor();
        if (!cursor.hasSelection()) {
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        }
        const auto text = cursor.selectedText().replace(QChar::ParagraphSeparator, u'\n');
        if (text.trimmed().isEmpty()) {
            QMessageBox::information(this, japanese ? QStringLiteral("文章作成ツール") : QStringLiteral("Writing Tools"),
                japanese ? QStringLiteral("処理する文章を選択してください。")
                         : QStringLiteral("Select the text you want to work on."));
            return;
        }
        const auto edited = EditWithMacWritingTools(text, japanese);
        if (edited && *edited != text) {
            cursor.insertText(*edited);
            setTextCursor(cursor);
        }
    }
#endif

    void copy()
    {
        if (mouseRectangle_)
            QApplication::clipboard()->setText(SelectRectangle(*mouseRectangle_));
        else
            QPlainTextEdit::copy();
    }

    void cut()
    {
        if (!mouseRectangle_) {
            QPlainTextEdit::cut();
            return;
        }
        copy();
        ReplaceMouseRectangle({QString()});
    }

    void paste()
    {
        if (!mouseRectangle_) {
            QPlainTextEdit::paste();
            return;
        }
        auto text = QApplication::clipboard()->text();
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
        if (!text.isEmpty())
            ReplaceMouseRectangle(text.split(u'\n'), true);
    }

    void SetLineNumbers(bool visible)
    {
        lineNumbers_ = visible;
        gutter_.setVisible(visible);
        ResizeGutter();
    }

    bool HasLineNumbers() const { return viewportMargins().left() > 0; }

    void SetHighlight(bool enabled)
    {
        highlightEnabled_ = enabled;
        RefreshExtensionHighlight();
    }

    void RefreshExtensionHighlight()
    {
        extensionHighlighter_.reset();
        highlighter_.reset();
        if (!highlightEnabled_)
            return;
        const auto suffix = QStringLiteral(".") + QFileInfo(path_).suffix().toLower();
        if (SyntaxDefinitions().value("extensions").toObject().contains(suffix)) {
            extensionHighlighter_ = std::make_unique<ExtensionHighlighter>(document(), path_, syntaxColors_);
        } else if (path_.isEmpty()) {
            highlighter_ = std::make_unique<SourceHighlighter>(document(), syntaxColors_);
        }
    }

    void SetSyntaxColors(const SyntaxColors& colors)
    {
        syntaxColors_ = colors;
        if (extensionHighlighter_)
            RefreshExtensionHighlight();
        else if (highlighter_)
            highlighter_->SetColors(colors);
    }

    int LineCount() const { return blockCount(); }
    int CurrentLine() const { return textCursor().blockNumber() + 1; }

    QString SelectRectangle(const Rectangle& rectangle)
    {
        QList<QTextEdit::ExtraSelection> selections;
        QStringList rows;
        for (auto block = document()->findBlockByNumber(rectangle.firstLine - 1);
             block.isValid() && block.blockNumber() < rectangle.lastLine; block = block.next()) {
            const auto row = block.text();
            const auto bounds = ColumnBounds(row, rectangle);
            rows.append(row.mid(bounds.start, bounds.end - bounds.start));
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(block);
            selection.cursor.setPosition(block.position() + bounds.start);
            selection.cursor.setPosition(block.position() + bounds.end, QTextCursor::KeepAnchor);
            selection.format.setBackground(palette().highlight());
            selection.format.setForeground(palette().highlightedText());
            selections.append(selection);
        }
        setExtraSelections(selections);
        return rows.join(u'\n');
    }

    bool EditRectangle(const Rectangle& rectangle, const QStringList& replacements, bool fitPaste = false)
    {
        const int selectedRows = rectangle.lastLine - rectangle.firstLine + 1;
        if (replacements.isEmpty() || (!fitPaste && replacements.size() != 1 && replacements.size() != selectedRows))
            return false;
        const qsizetype rows = fitPaste && replacements.size() > 1 ? replacements.size() : selectedRows;
        auto block = document()->findBlockByNumber(rectangle.firstLine - 1);
        if (!block.isValid())
            return false;
        const auto start = block.position();
        int end = start;
        QString updated;
        for (qsizetype i = 0; i < rows; ++i) {
            const auto row = block.isValid() ? block.text() : QString();
            auto columns = rectangle;
            if (i >= selectedRows)
                columns.right = columns.left;
            const auto bounds = ColumnBounds(row, columns);
            const auto& replacement = replacements[replacements.size() == 1 ? 0 : i];
            if (i)
                updated += u'\n';
            updated += QStringView(row).first(bounds.start);
            if (!replacement.isEmpty() && bounds.padding)
                updated += QString(bounds.padding, u' ');
            updated += replacement;
            updated += QStringView(row).sliced(bounds.end);
            if (block.isValid()) {
                end = block.position() + row.size();
                block = block.next();
            }
        }
        setExtraSelections({});
        QTextCursor range(document());
        range.setPosition(start);
        range.setPosition(end, QTextCursor::KeepAnchor);
        if (range.selectedText().replace(QChar::ParagraphSeparator, u'\n') != updated)
            range.insertText(updated);
        setTextCursor(range);
        return true;
    }

    void SetGrepNavigation(std::function<bool(int)> navigate)
    {
        grepNavigation_ = std::move(navigate);
    }

    bool ActivateGrepLine(int line)
    {
        if (!grepNavigation_)
            return false;
        const auto navigate = grepNavigation_;
        return navigate(line);
    }

    void GoToLine(int line)
    {
        const auto block = document()->findBlockByNumber(line - 1);
        if (block.isValid()) {
            ClearMouseRectangle();
            setTextCursor(QTextCursor(block));
            ensureCursorVisible();
        }
    }

    int CurrentColumn() const
    {
        const auto cursor = textCursor();
        const auto cell = QFontMetricsF(font()).horizontalAdvance(u' ');
        if (cell <= 0)
            return 1;
        if (const auto* cached = cursor.block().layout(); cached && cached->lineCount() == 1) {
            const auto line = cached->lineAt(0);
            return qRound((line.cursorToX(cursor.positionInBlock()) - line.cursorToX(0)) / cell) + 1;
        }
        const auto row = cursor.block().text();
        QTextLayout layout(row, font());
        QTextOption option;
        option.setTabStopDistance(tabStopDistance());
        layout.setTextOption(option);
        layout.beginLayout();
        auto line = layout.createLine();
        if (line.isValid())
            line.setLineWidth(std::numeric_limits<int>::max());
        layout.endLayout();
        if (!line.isValid())
            return 1;
        return qRound(line.cursorToX(cursor.positionInBlock()) / cell) + 1;
    }

    QString LineEnding() const
    {
        if (ending_ == "\r\n")
            return QStringLiteral("CRLF");
        if (ending_ == "\r")
            return QStringLiteral("CR");
        return QStringLiteral("LF");
    }

    bool Find(const QString& term, bool backwards, Qt::CaseSensitivity sensitivity, bool wrap = true)
    {
        if (term.isEmpty())
            return false;
        QTextDocument::FindFlags flags;
        if (backwards)
            flags |= QTextDocument::FindBackward;
        if (sensitivity == Qt::CaseSensitive)
            flags |= QTextDocument::FindCaseSensitively;
        auto match = document()->find(term, textCursor(), flags);
        if (match.isNull() && wrap)
            match = document()->find(term, backwards ? document()->characterCount() - 1 : 0, flags);
        if (match.isNull())
            return false;
        setTextCursor(match);
        return true;
    }

    bool ReplaceMatch(const QString& term, const QString& replacement, Qt::CaseSensitivity sensitivity, bool wrap = true)
    {
        if (term.isEmpty())
            return false;
        auto cursor = textCursor();
        if (!cursor.hasSelection() || cursor.selectedText().compare(term, sensitivity) != 0) {
            if (!Find(term, false, sensitivity, wrap))
                return false;
            cursor = textCursor();
        }
        cursor.insertText(replacement);
        setTextCursor(cursor);
        return true;
    }

    qsizetype ReplaceAll(const QString& term, const QString& replacement, Qt::CaseSensitivity sensitivity)
    {
        if (term.isEmpty())
            return 0;
        const auto view = model_.Text();
        const QString text = QString::fromUtf16(view.data(), static_cast<qsizetype>(view.size()));
        const auto first = text.indexOf(term, 0, sensitivity);
        if (first < 0)
            return 0;

        QString updated;
        qsizetype count = 0;
        qsizetype end = first;
        for (auto hit = first; hit >= 0; hit = text.indexOf(term, end, sensitivity)) {
            updated += QStringView(text).sliced(end, hit - end);
            updated += replacement;
            end = hit + term.size();
            ++count;
        }
        QTextCursor range(document());
        range.setPosition(static_cast<int>(first));
        range.setPosition(static_cast<int>(end), QTextCursor::KeepAnchor);
        range.insertText(updated);
        setTextCursor(range);
        return count;
    }

    void MarkSearchStart()
    {
        searchStart_ = textCursor().position();
    }

    void ReturnToSearchStart()
    {
        if (!searchStart_)
            return;
        auto cursor = textCursor();
        const auto text = model_.Text();
        auto position = std::min(static_cast<std::size_t>(*searchStart_), text.size());
        if (position < text.size() && QChar::isLowSurrogate(text[position]))
            --position;
        cursor.setPosition(static_cast<int>(position));
        setTextCursor(cursor);
        ensureCursorVisible();
    }

    bool FindRegex(const QRegularExpression& expression, bool backwards, bool wrap)
    {
        if (!expression.isValid() || expression.pattern().isEmpty())
            return false;
        const QString text = SearchText();
        const auto cursor = textCursor();
        const auto anchor = backwards ? cursor.selectionStart() : cursor.selectionEnd();
        const bool repeatedZero = !cursor.hasSelection() && zeroSearchPosition_ == anchor &&
            zeroSearchExpression_ == expression;
        QRegularExpressionMatch found;
        if (backwards) {
            auto matches = expression.globalMatch(text);
            QRegularExpressionMatch last;
            while (matches.hasNext()) {
                const auto match = matches.next();
                last = match;
                if (match.capturedEnd() <= anchor &&
                    !(repeatedZero && match.capturedStart() == anchor && match.capturedEnd() == anchor))
                    found = match;
                else if (found.hasMatch() || !wrap)
                    break;
            }
            if (!found.hasMatch() && wrap)
                found = last;
        } else {
            auto matches = expression.globalMatch(text, anchor);
            while (matches.hasNext()) {
                const auto match = matches.next();
                if (!repeatedZero || match.capturedStart() != anchor || match.capturedEnd() != anchor) {
                    found = match;
                    break;
                }
            }
            if (!found.hasMatch() && wrap)
                found = expression.match(text);
        }
        if (!found.hasMatch())
            return false;
        auto selection = textCursor();
        selection.setPosition(static_cast<int>(found.capturedStart()));
        selection.setPosition(static_cast<int>(found.capturedEnd()), QTextCursor::KeepAnchor);
        setTextCursor(selection);
        zeroSearchPosition_ = selection.hasSelection() ? -1 : selection.position();
        zeroSearchExpression_ = expression;
        return true;
    }

    bool ReplaceRegexMatch(const QRegularExpression& expression, const QString& replacement, bool wrap)
    {
        if (!expression.isValid() || expression.pattern().isEmpty())
            return false;
        auto cursor = textCursor();
        const auto text = SearchText();
        const auto atCursor = [&] {
            return expression.match(text, cursor.selectionStart(), QRegularExpression::NormalMatch,
                                    QRegularExpression::AnchorAtOffsetMatchOption);
        };
        auto match = atCursor();
        if (!match.hasMatch() || match.capturedEnd() != cursor.selectionEnd()) {
            if (!FindRegex(expression, false, wrap))
                return false;
            cursor = textCursor();
            match = atCursor();
        }
        cursor.insertText(ExpandSearchReplacement(replacement, match));
        setTextCursor(cursor);
        return true;
    }

    qsizetype ReplaceRegexAll(const QRegularExpression& expression, const QString& replacement)
    {
        if (!expression.isValid() || expression.pattern().isEmpty())
            return 0;
        const auto text = SearchText();
        auto matches = expression.globalMatch(text);
        if (!matches.hasNext())
            return 0;
        auto match = matches.next();
        const auto first = match.capturedStart();
        auto end = first;
        qsizetype count = 0;
        QString updated;
        for (;;) {
            updated += QStringView(text).sliced(end, match.capturedStart() - end);
            updated += ExpandSearchReplacement(replacement, match);
            end = match.capturedEnd();
            ++count;
            if (!matches.hasNext())
                break;
            match = matches.next();
        }
        QTextCursor range(document());
        range.setPosition(static_cast<int>(first));
        range.setPosition(static_cast<int>(end), QTextCursor::KeepAnchor);
        range.insertText(updated);
        setTextCursor(range);
        return count;
    }

    bool Modified() const { return model_.Modified() || encoding_ != savedEncoding_; }
    const QString& Path() const { return path_; }
    Encoding FileEncoding() const { return encoding_; }
    Encoding DiskEncoding() const { return savedEncoding_; }

    void SetGeneratedText(const QString& text)
    {
        ClearMouseRectangle();
        searchStart_ = {};
        model_ = sakura::Document(text.toStdU16String());
        RestoreModel();
        moveCursor(QTextCursor::Start);
    }

    bool ChangeEncoding(Encoding encoding, QString& error, const ConfirmEncodingLoss& confirm = {})
    {
        error.clear();
        if (encoding != encoding_) {
            std::optional<QString> replacement;
            if (encoding == Encoding::Cp932) {
                if (!Serialize(encoding, ending_, error, replacement, confirm))
                    return false;
            }
            encoding_ = encoding;
            if (replacement)
                ApplyEncodingReplacement(*replacement);
            document()->setModified(Modified());
        }
        return true;
    }

    bool Load(const QString& path, QString& error, std::optional<Encoding> requested = Encoding::Utf8)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            error = file.errorString();
            return false;
        }
        auto bytes = file.readAll();
        if (file.error() != QFileDevice::NoError) {
            error = file.errorString();
            return false;
        }
        auto encoding = requested.value_or(Encoding::Utf8);
        const bool bom = encoding == Encoding::Utf8 && bytes.startsWith("\xef\xbb\xbf");
        const auto input = QByteArrayView(bytes).sliced(bom ? 3 : 0);
        QStringDecoder decoder(QStringDecoder::Utf8,
                               QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
        QString text;
        if (encoding == Encoding::Utf8) {
            text = decoder(input);
            if (decoder.hasError() && !requested && !bom)
                encoding = Encoding::Cp932;
        }
        if (encoding == Encoding::Cp932) {
            const auto utf8 = Transcode(input, "CP932", "UTF-8");
            if (!utf8) {
                error = tr("This file contains an invalid Extended Shift-JIS byte sequence.");
                return false;
            }
            text = QString::fromUtf8(*utf8);
        }
        if ((encoding == Encoding::Utf8 && decoder.hasError()) || text.contains(QChar::Null) ||
            text.contains(QChar::LineSeparator) || text.contains(QChar::ParagraphSeparator)) {
            error = tr("The file contains invalid or unsupported text.");
            return false;
        }

        QByteArrayView ending;
        for (qsizetype i = 0; i < text.size(); ++i) {
            QByteArrayView current;
            if (text[i] == u'\r') {
                if (i + 1 < text.size() && text[i + 1] == u'\n') {
                    current = "\r\n";
                    ++i;
                } else {
                    current = "\r";
                }
            } else if (text[i] == u'\n') {
                current = "\n";
            } else {
                continue;
            }
            if (!ending.isEmpty() && ending != current) {
                error = tr("This file uses mixed line endings.");
                return false;
            }
            ending = current;
        }
        if (ending == "\r\n")
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        else if (ending == "\r")
            text.replace(u'\r', u'\n');

        ClearMouseRectangle();
        searchStart_ = {};
        model_ = sakura::Document(text.toStdU16String());
        path_ = path;
        savedBytes_ = std::move(bytes);
        bom_ = bom;
        encoding_ = savedEncoding_ = encoding;
        ending_ = ending.isEmpty() ? QByteArray("\n") : ending.toByteArray();
        RestoreModel();
        moveCursor(QTextCursor::Start);
        RefreshExtensionHighlight();
        return true;
    }

    bool Save(const QString& path, QString& error, std::optional<Encoding> requested = {},
              const ConfirmEncodingLoss& confirm = {}, QByteArray ending = {})
    {
        error.clear();
        const auto encoding = requested.value_or(encoding_);
        if (ending.isEmpty())
            ending = ending_;
        std::optional<QString> replacement;
        const auto bytes = !model_.Modified() && !path_.isEmpty() && encoding == savedEncoding_ && ending == ending_
            ? std::optional<QByteArray>(savedBytes_) : Serialize(encoding, ending, error, replacement, confirm);
        if (!bytes)
            return false;

        const QFileInfo destination(path);
        if (!path_.isEmpty() &&
            (path == path_ || (destination.exists() && destination == QFileInfo(path_)))) {
            QFile previous(path);
            if (!previous.open(QIODevice::ReadOnly) || previous.readAll() != savedBytes_ ||
                previous.error() != QFileDevice::NoError) {
                error = tr("The file changed or became unreadable. Use Save As to keep your edits.");
                return false;
            }
        }

        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(*bytes) != bytes->size() || !file.commit()) {
            error = file.errorString();
            return false;
        }
        path_ = path;
        savedBytes_ = *bytes;
        encoding_ = savedEncoding_ = encoding;
        ending_ = std::move(ending);
        bom_ = encoding == Encoding::Utf8 && bom_;
        if (replacement)
            ApplyEncodingReplacement(*replacement);
        model_.MarkSaved();
        document()->setModified(false);
        RefreshExtensionHighlight();
        return true;
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::RightButton && mouseRectangle_) {
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton)
            ClearMouseRectangle();
        if (event->button() == Qt::LeftButton &&
            (rectangleMode_ || event->modifiers().testFlag(Qt::AltModifier))) {
            setFocus();
            dragAnchor_ = RectanglePosition(event->position());
            setTextCursor(cursorForPosition(event->position().toPoint()));
            UpdateMouseRectangle(event->position());
            event->accept();
            return;
        }
        QPlainTextEdit::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton &&
            ActivateGrepLine(cursorForPosition(event->position().toPoint()).blockNumber() + 1)) {
            event->accept();
            return;
        }
        QPlainTextEdit::mouseDoubleClickEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (dragAnchor_) {
            UpdateMouseRectangle(event->position());
            event->accept();
            return;
        }
        QPlainTextEdit::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (dragAnchor_ && event->button() == Qt::LeftButton) {
            if (RectanglePosition(event->position()) == *dragAnchor_)
                ClearMouseRectangle();
            else {
                UpdateMouseRectangle(event->position());
                dragAnchor_.reset();
            }
            event->accept();
            return;
        }
        QPlainTextEdit::mouseReleaseEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent* event) override
    {
        const QSettings settings("SakuraEditorCross", "SakuraEditorCross");
        const bool japanese = settings.value("view/language", "ja") == QStringLiteral("ja");
        const auto label = [japanese](const char* en, const char* ja) {
            return QString::fromUtf8(japanese ? ja : en);
        };
        const bool rectangular = mouseRectangle_.has_value();
        const bool selected = rectangular || textCursor().hasSelection();

        QMenu menu(this);
        auto* cutAction = menu.addAction(label("Cut", "切り取り"));
        auto* copyAction = menu.addAction(label("Copy", "コピー"));
        auto* pasteAction = menu.addAction(label("Paste", "貼り付け"));
        auto* deleteAction = menu.addAction(label("Delete", "削除"));
        cutAction->setEnabled(selected);
        copyAction->setEnabled(selected);
        pasteAction->setEnabled(canPaste());
        deleteAction->setEnabled(selected);
        QAction* selectAllAction = nullptr;
        if (!rectangular) {
            menu.addSeparator();
            selectAllAction = menu.addAction(label("Select All", "すべて選択"));
        }
#ifdef Q_OS_MAC
        QAction* writingToolsAction = nullptr;
        if (!rectangular && selected && HasMacWritingToolsAPI()) {
            menu.addSeparator();
            writingToolsAction = menu.addAction(label("Writing Tools…", "文章作成ツール…"));
        }
#endif
        event->accept();
        const auto* chosen = menu.exec(event->globalPos());
        if (!chosen)
            return;
#ifdef Q_OS_MAC
        if (chosen == writingToolsAction) {
            ShowWritingTools(japanese);
            return;
        }
#endif
        if (chosen == cutAction)
            cut();
        else if (chosen == copyAction)
            copy();
        else if (chosen == pasteAction)
            paste();
        else if (chosen == deleteAction) {
            if (mouseRectangle_)
                ReplaceMouseRectangle({QString()});
            else
                textCursor().removeSelectedText();
        } else if (chosen == selectAllAction) {
            selectAll();
        }
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride) {
            const auto* key = static_cast<QKeyEvent*>(event);
            if (key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo)) {
                event->accept();
                return true;
            }
        }
        return QPlainTextEdit::event(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->matches(QKeySequence::Undo)) {
            UndoEdit();
            event->accept();
            return;
        }
        if (event->matches(QKeySequence::Redo)) {
            RedoEdit();
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
            ActivateGrepLine(CurrentLine())) {
            event->accept();
            return;
        }
        if (mouseRectangle_) {
            switch (event->key()) {
            case Qt::Key_Control:
            case Qt::Key_Meta:
            case Qt::Key_Shift:
            case Qt::Key_Alt:
            case Qt::Key_AltGr:
                event->accept();
                return;
            default:
                break;
            }
            if (event->matches(QKeySequence::Copy)) {
                copy();
                return;
            }
            if (event->matches(QKeySequence::Cut)) {
                cut();
                return;
            }
            if (event->matches(QKeySequence::Paste)) {
                paste();
                return;
            }
            if (event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) {
                ReplaceMouseRectangle({QString()});
                return;
            }
            if (!event->text().isEmpty() && event->text().front().isPrint() &&
                !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))) {
                ReplaceMouseRectangle({event->text()});
                return;
            }
            ClearMouseRectangle();
            if (event->key() == Qt::Key_Escape)
                return;
        }
        QPlainTextEdit::keyPressEvent(event);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QPlainTextEdit::resizeEvent(event);
        ResizeGutter();
    }

    QMimeData* createMimeDataFromSelection() const override
    {
        auto* data = new QMimeData;
        auto text = textCursor().selectedText();
        text.replace(QChar::ParagraphSeparator, u'\n');
        data->setText(text);
        return data;
    }

private:
    QString SearchText() const
    {
        const auto text = model_.Text();
        return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
    }

    static std::optional<QByteArray> EncodeCp932(QByteArrayView bytes)
    {
        auto encoded = Transcode(bytes, "UTF-8", "CP932");
        if (encoded && Transcode(*encoded, "CP932", "UTF-8") == bytes)
            return encoded;
        return std::nullopt;
    }

    static QString ReplaceUnencodableCp932(QStringView value)
    {
        QString result;
        result.reserve(value.size());
        QHash<uint, bool> representable;
        for (qsizetype offset = 0; offset < value.size();) {
            const auto first = value[offset];
            const bool surrogatePair = first.isHighSurrogate() && offset + 1 < value.size() &&
                value[offset + 1].isLowSurrogate();
            const auto character = value.mid(offset, surrogatePair ? 2 : 1);
            if (first.unicode() < 0x80 && first != u'\\' && first != u'~') {
                result.append(character);
            } else {
                const uint codePoint = surrogatePair ? QChar::surrogateToUcs4(first, character[1]) : first.unicode();
                if (!representable.contains(codePoint))
                    representable.insert(codePoint, EncodeCp932(character.toUtf8()).has_value());
                if (representable.value(codePoint))
                    result.append(character);
                else
                    result.append(QStringLiteral("??"));
            }
            offset += character.size();
        }
        return result;
    }

    void ApplyEncodingReplacement(const QString& replacement)
    {
        ClearMouseRectangle();
        QTextCursor cursor(document());
        cursor.select(QTextCursor::Document);
        cursor.insertText(replacement);
    }

    std::optional<QByteArray> Serialize(Encoding encoding, const QByteArray& ending, QString& error,
                                        std::optional<QString>& replacement, const ConfirmEncodingLoss& confirm) const
    {
        const auto text = model_.Text();
        const auto value = QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
        if (value.contains(QChar::Null) || value.contains(QChar::LineSeparator) ||
            value.contains(QChar::ParagraphSeparator)) {
            error = tr("Remove NUL or Unicode paragraph/line separators before saving.");
            return std::nullopt;
        }
        const auto withLineEndings = [&ending](QStringView content) {
            auto bytes = content.toUtf8();
            if (ending != "\n")
                bytes.replace("\n", ending);
            return bytes;
        };
        auto bytes = withLineEndings(value);
        if (encoding == Encoding::Cp932) {
            if (auto encoded = EncodeCp932(bytes))
                return encoded;
            if (confirm) {
                auto converted = ReplaceUnencodableCp932(value);
                if (converted != value) {
                    if (auto encoded = EncodeCp932(withLineEndings(converted))) {
                        if (!confirm())
                            return std::nullopt;
                        replacement = std::move(converted);
                        return encoded;
                    }
                }
            }
            error = tr("Some characters cannot be saved losslessly as Extended Shift-JIS. Choose UTF-8 to keep all characters.");
            return std::nullopt;
        }
        if (bom_)
            bytes.prepend("\xef\xbb\xbf");
        return bytes;
    }

    void ClearMouseRectangle()
    {
        if (mouseRectangle_)
            setExtraSelections({});
        dragAnchor_.reset();
        mouseRectangle_.reset();
    }

    bool ReplaceMouseRectangle(const QStringList& replacement, bool fitPaste = false)
    {
        const auto rectangle = *mouseRectangle_;
        if (!EditRectangle(rectangle, replacement, fitPaste))
            return false;
        ClearMouseRectangle();
        return true;
    }

    QPoint RectanglePosition(const QPointF& position) const
    {
        const auto cursor = cursorForPosition(position.toPoint());
        const auto cell = QFontMetricsF(font()).horizontalAdvance(u' ');
        qreal x = position.x() - contentOffset().x() - document()->documentMargin();
        if (IsWrapped()) {
            const auto row = cursor.block().text();
            QTextLayout layout(row, font());
            QTextOption option;
            option.setTabStopDistance(tabStopDistance());
            layout.setTextOption(option);
            layout.beginLayout();
            auto line = layout.createLine();
            if (line.isValid()) {
                line.setLineWidth(std::numeric_limits<int>::max());
                x = line.cursorToX(cursor.positionInBlock());
            }
            layout.endLayout();
        }
        return {std::max(1, qRound(x / cell) + 1), cursor.blockNumber() + 1};
    }

    void UpdateMouseRectangle(const QPointF& position)
    {
        const auto target = RectanglePosition(position);
        mouseRectangle_ = Rectangle{std::min(dragAnchor_->y(), target.y()),
                                    std::max(dragAnchor_->y(), target.y()),
                                    std::min(dragAnchor_->x(), target.x()),
                                    std::max(dragAnchor_->x(), target.x())};
        SelectRectangle(*mouseRectangle_);
    }

    struct Bounds { int start; int end; int padding; };

    // Based on CNativeW::GetKetaOfChar and CLayoutMgr::LayoutToLogicEx.
    // The column stays before a wide character or tab until the entire cell is crossed.
    Bounds ColumnBounds(const QString& row, const Rectangle& rectangle) const
    {
        const QFontMetricsF metrics(font());
        const auto cell = metrics.horizontalAdvance(u' ');
        const int tabWidth = cell > 0 ? std::max(1, qRound(tabStopDistance() / cell)) : 4;
        const int left = rectangle.left - 1;
        const int right = rectangle.right - 1;
        int offsetLeft = 0;
        int offsetRight = 0;
        int column = 0;
        QTextBoundaryFinder boundaries(QTextBoundaryFinder::Grapheme, row);
        for (int start = 0; start < row.size() && column < right; ) {
            const int end = static_cast<int>(boundaries.toNextBoundary());
            if (end <= start)
                break;
            const QChar first = row.at(start);
            int width = 1;
            if (first == u'\t') {
                width = tabWidth - column % tabWidth;
            } else if (first.isHighSurrogate()) {
                width = 2;
            } else if (first.unicode() > 0x00a0 &&
                       !(first.unicode() >= 0xff61 && first.unicode() <= 0xff9f) && cell > 0) {
                const auto glyph = QStringView(row).sliced(start, end - start);
                width = metrics.horizontalAdvance(glyph.toString()) >= cell * 1.5 ? 2 : 1;
            }
            column += width;
            if (column <= left)
                offsetLeft = end;
            if (column <= right)
                offsetRight = end;
            start = end;
        }
        return {offsetLeft, offsetRight, std::max(0, left - column)};
    }

    void ResizeGutter()
    {
        const auto metrics = fontMetrics();
        const int width = lineNumbers_ ? 15 + metrics.horizontalAdvance(QString::number(blockCount())) : 0;
        const int height = fontMetrics().height() + 4;
        if (viewportMargins().left() != width || viewportMargins().top() != height)
            setViewportMargins(width, height, 0, 0);
        const auto area = contentsRect();
        gutter_.setGeometry(area.left(), viewport()->geometry().top(), width, viewport()->height());
        ruler_.setGeometry(area.left(), area.top(), area.width(), height);
        ruler_.update();
    }

    void PaintRuler(const QRect& rect)
    {
        QPainter painter(&ruler_);
        painter.fillRect(rect, palette().alternateBase());
        painter.setPen(palette().color(QPalette::Mid));
        const auto cell = QFontMetricsF(font()).horizontalAdvance(u' ');
        if (cell <= 0)
            return;
        const auto origin = viewport()->geometry().left() + contentOffset().x() + document()->documentMargin();
        const int bottom = ruler_.height() - 1;
        painter.drawLine(0, bottom, ruler_.width(), bottom);
        const int first = std::max(0, static_cast<int>(std::floor(-origin / cell)));
        const int last = first + static_cast<int>(ruler_.width() / cell) + 2;
        painter.setFont(font());
        for (int column = first; column <= last; ++column) {
            const int x = qRound(origin + column * cell);
            if (x < viewport()->geometry().left())
                continue;
            const int tick = column % 10 == 0 ? bottom : column % 5 == 0 ? 7 : 3;
            painter.drawLine(x, bottom, x, bottom - tick);
            if (column % 10 == 0)
                painter.drawText(x + 2, fontMetrics().ascent(), QString::number(column / 10));
        }
        painter.setPen(palette().color(QPalette::Highlight));
        const auto caret = cursorRect();
        const int x = viewport()->geometry().left() + caret.x();
        painter.drawLine(x, 0, x, bottom);
    }

    void paintEvent(QPaintEvent* event) override
    {
        QPlainTextEdit::paintEvent(event);
        QPainter painter(viewport());
        painter.setPen(palette().color(QPalette::Highlight));
        const auto caret = cursorRect();
        painter.drawLine(0, caret.bottom(), viewport()->width(), caret.bottom());
    }

    void PaintGutter(const QRect& rect)
    {
        QPainter painter(&gutter_);
        painter.fillRect(rect, palette().alternateBase());
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawLine(gutter_.width() - 1, rect.top(), gutter_.width() - 1, rect.bottom());
        painter.setFont(font());
        painter.setPen(palette().color(QPalette::Text));
        auto block = firstVisibleBlock();
        while (block.isValid()) {
            const auto top = blockBoundingGeometry(block).translated(contentOffset()).top();
            if (top > rect.bottom())
                break;
            if (block.isVisible() && top + blockBoundingRect(block).height() >= rect.top()) {
                painter.drawText(0, qRound(top), gutter_.width() - 6, fontMetrics().height(),
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(block.blockNumber() + 1));
            }
            block = block.next();
        }
    }

    void RestoreModel()
    {
        grepNavigation_ = {};
        zeroSearchPosition_ = -1;
        const auto position = textCursor().position();
        {
            const QScopedValueRollback restoring(restoring_, true);
            const auto text = model_.Text();
            setPlainText(QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size())));
        }
        auto cursor = textCursor();
        cursor.setPosition(std::min(position, document()->characterCount() - 1));
        setTextCursor(cursor);
        document()->setModified(Modified());
    }

    LineNumberArea ruler_{this, [this](const QRect& rect) { PaintRuler(rect); }};
    LineNumberArea gutter_{this, [this](const QRect& rect) { PaintGutter(rect); }};
    sakura::Document model_;
    std::function<bool(int)> grepNavigation_;
    std::optional<int> searchStart_;
    int zeroSearchPosition_ = -1;
    QRegularExpression zeroSearchExpression_;
    std::optional<int> recordingOrigin_;
    sakura::EditMacro recording_;
    bool rectangleMode_ = false;
    std::optional<QPoint> dragAnchor_;
    std::optional<Rectangle> mouseRectangle_;
    bool restoring_ = false;
    bool lineNumbers_ = true;
    bool bom_ = false;
    Encoding encoding_ = Encoding::Utf8;
    Encoding savedEncoding_ = Encoding::Utf8;
    QString path_;
    QByteArray savedBytes_;
    QByteArray ending_ = "\n";
    bool highlightEnabled_ = true;
    SyntaxColors syntaxColors_;
    std::unique_ptr<SourceHighlighter> highlighter_;
    std::unique_ptr<ExtensionHighlighter> extensionHighlighter_;
};

class MarkdownPreview : public QTextBrowser {
public:
    explicit MarkdownPreview(Editor& editor) : QTextBrowser(&editor), editor_(editor)
    {
        setObjectName(QStringLiteral("markdownPreview"));
        setWindowFlag(Qt::Dialog);
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_QuitOnClose, false);
        resize(740, 600);
        setOpenLinks(false);
        connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
            if (link.scheme() == QStringLiteral("https") || link.scheme() == QStringLiteral("http"))
                QDesktopServices::openUrl(link);
            else if (link.path().isEmpty() && link.hasFragment())
                scrollToAnchor(link.fragment());
        });
        refresh_.setSingleShot(true);
        refresh_.setInterval(180);
        connect(&refresh_, &QTimer::timeout, this, &MarkdownPreview::Refresh);
        connect(&editor_, &QPlainTextEdit::textChanged, this, [this] { refresh_.start(); });
        connect(&editor_, &QWidget::windowTitleChanged, this, [this] { refresh_.start(); });
        Refresh();
    }

protected:
    QVariant loadResource(int type, const QUrl& name) override
    {
        if (type != QTextDocument::ImageResource)
            return {};
        const QUrl url = document()->baseUrl().resolved(name);
        if (url.isLocalFile())
            return QImage(url.toLocalFile());
        if (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https"))
            return {};
        const auto existing = remoteImages_.constFind(url);
        if (existing != remoteImages_.cend())
            return existing->isNull() ? QVariant{} : QVariant(*existing);

        remoteImages_.insert(url, QImage{});
        QNetworkRequest request(url);
        request.setTransferTimeout(15000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        auto* reply = network_.get(request);
        constexpr qint64 maxImageBytes = 10 * 1024 * 1024;
        reply->setReadBufferSize(maxImageBytes + 1);
        connect(reply, &QNetworkReply::readyRead, this, [reply] {
            if (reply->bytesAvailable() > maxImageBytes)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
            if (reply->error() == QNetworkReply::NoError && reply->bytesAvailable() <= maxImageBytes) {
                auto image = QImage::fromData(reply->readAll());
                if (!image.isNull()) {
                    remoteImages_[url] = std::move(image);
                    refresh_.start();
                }
            }
            reply->deleteLater();
        });
        return {};
    }

private:
    void Refresh()
    {
        const int scrollPosition = verticalScrollBar()->value();
        const QString base = editor_.Path().isEmpty() ? QString{} :
            QFileInfo(editor_.Path()).absolutePath() + u'/';
        document()->setBaseUrl(base.isEmpty() ? QUrl{} : QUrl::fromLocalFile(base));
        document()->setMarkdown(editor_.toPlainText(), QTextDocument::MarkdownDialectGitHub);
        verticalScrollBar()->setValue(scrollPosition);
    }

    Editor& editor_;
    QTimer refresh_;
    QHash<QUrl, QImage> remoteImages_;
    QNetworkAccessManager network_;
};

class Window : public QMainWindow {
public:
    explicit Window(bool persistRecent = true) : persistRecent_(persistRecent)
    {
        setWindowTitle("Lilac Editor");
        resize(900, 620);
        menuBar()->setNativeMenuBar(false);
        setCentralWidget(tabs_);
        tabs_->setTabsClosable(true);
        tabs_->setMovable(true);
        tabs_->setDocumentMode(true);
        tabs_->tabBar()->setElideMode(Qt::ElideMiddle);
        tabs_->tabBar()->setExpanding(false);
        tabs_->setAcceptDrops(true);
        tabs_->installEventFilter(this);
        tabs_->tabBar()->setAcceptDrops(true);
        tabs_->tabBar()->installEventFilter(this);
        tabs_->setStyleSheet(QStringLiteral(R"(
            QTabWidget::pane { border: 0; border-top: 1px solid palette(mid); }
            QTabBar::tab {
                background: palette(window);
                color: palette(window-text);
                border: 1px solid palette(mid);
                border-radius: 4px;
                padding: 4px 9px;
                margin: 2px 3px 2px 0;
                max-width: 320px;
            }
            QTabBar::tab:selected {
                background: palette(base);
                border-bottom: 2px solid palette(highlight);
            }
        )"));
        connect(tabs_, &QTabWidget::tabCloseRequested, this, &Window::CloseTab);
        auto* tabBar = tabs_->tabBar();
        tabBar->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tabBar, &QWidget::customContextMenuRequested, this, [this, tabBar](const QPoint& point) {
            auto* editor = static_cast<Editor*>(tabs_->widget(tabBar->tabAt(point)));
            if (!editor)
                return;
            QMenu menu;
            menu.addAction(markdownPreviewAction_->text(), editor, [this, editor] { ShowMarkdownPreview(*editor); });
            menu.exec(tabBar->mapToGlobal(point));
        });
        auto* file = menuBar()->addMenu(tr("&File"));
        Register("new", file->addAction(tr("&New Tab"), QKeySequence::New, this, [this] { NewTab(); }));
        Register("open", file->addAction(tr("&Open…"), QKeySequence::Open, this, &Window::ChooseFile));
        BuildRecentMenu(file);
        auto* encoding = file->addMenu(tr("Change Save Encoding"));
        auto* formats = new QActionGroup(encoding);
        utf8EncodingAction_ = encoding->addAction(tr("UTF-8"), this, [this] { ChooseSaveEncoding(Encoding::Utf8); });
        cp932EncodingAction_ = encoding->addAction(tr("Extended Shift-JIS"), this,
                                                   [this] { ChooseSaveEncoding(Encoding::Cp932); });
        for (auto* action : {utf8EncodingAction_, cp932EncodingAction_}) {
            action->setCheckable(true);
            formats->addAction(action);
        }
        connect(tabs_, &QTabWidget::currentChanged, this, [this] { UpdateEncodingChecks(); });
        Register("save", file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { Save(Current()); }));
        Register("saveAs", file->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, [this] { Save(Current(), true); }));
        file->addSeparator();
        Register("close", file->addAction(tr("&Close Tab"), QKeySequence::Close, this, [this] {
            CloseTab(tabs_->currentIndex());
        }));

        file->addSeparator();
        auto* quit = file->addAction(tr("&Quit"), QKeySequence::Quit, this, &Window::close);
        quit->setMenuRole(QAction::NoRole);

        auto* edit = menuBar()->addMenu(tr("&Edit"));
        Register("undo", edit->addAction(tr("&Undo"), QKeySequence::Undo, this, [this] { Current().UndoEdit(); }));
        Register("redo", edit->addAction(tr("&Redo"), QKeySequence::Redo, this, [this] { Current().RedoEdit(); }));
        edit->addSeparator();
        Register("cut", edit->addAction(tr("Cu&t"), QKeySequence::Cut, this, [this] { Current().cut(); }));
        Register("copy", edit->addAction(tr("&Copy"), QKeySequence::Copy, this, [this] { Current().copy(); }));
        Register("paste", edit->addAction(tr("&Paste"), QKeySequence::Paste, this, [this] { Current().paste(); }));
        Register("selectAll", edit->addAction(tr("Select All"), QKeySequence::SelectAll,
                                               this, [this] { Current().selectAll(); }));
#ifdef Q_OS_MAC
        edit->addSeparator();
        Register("emojiSymbols", edit->addAction(tr("Emoji && Symbols…"),
            QKeySequence(Qt::ControlModifier | Qt::MetaModifier | Qt::Key_Space), this, [this] {
                Current().setFocus(Qt::ShortcutFocusReason);
                ShowMacCharacterViewer();
            }));
#endif
#ifdef Q_OS_MAC
        if (HasMacWritingToolsAPI()) {
            edit->addSeparator();
            Register("writingTools", edit->addAction(tr("Writing Tools…"), this, [this] {
                Current().ShowWritingTools(settings_.value("view/language", "ja") == QStringLiteral("ja"));
            }));
        }
#endif
        rectangleAction_ = edit->addAction(tr("Mouse Rectangle Selection"));
        rectangleAction_->setCheckable(true);
        connect(rectangleAction_, &QAction::toggled, this, [this](bool enabled) {
            for (int tab = 0; tab < tabs_->count(); ++tab)
                static_cast<Editor*>(tabs_->widget(tab))->SetRectangleMode(enabled);
            UpdateRectangleStatus();
        });
        Register("rectangle", rectangleAction_);
        Register("rectangleByNumbers",
                 edit->addAction(tr("Rectangle by Line and Column…"), this, &Window::ShowRectangle));
        auto* search = menuBar()->addMenu(tr("&Search"));
        // Upstream CKeyBind.cpp binds F3 / Shift+F3 and Ctrl+F/R/G/J.
        Register("find", search->addAction(tr("&Find…"), QKeySequence::Find, this, [this] { ShowSearch(false); }));
        Register("findNext", search->addAction(tr("Find &Next"), QKeySequence(Qt::Key_F3),
                                              this, [this] { RepeatSearch(false); }));
        Register("findPrevious", search->addAction(tr("Find &Previous"),
            QKeySequence(Qt::SHIFT | Qt::Key_F3), this, [this] { RepeatSearch(true); }));
        Register("replace", search->addAction(tr("&Replace…"), QKeySequence(Qt::CTRL | Qt::Key_R),
                                             this, [this] { ShowSearch(true); }));
        Register("returnSearchStart", search->addAction(tr("Return to Search Start"),
            QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F3), this, [this] { Current().ReturnToSearchStart(); }));
        search->addSeparator();
        Register("grep", search->addAction(tr("&Grep…"), QKeySequence(Qt::CTRL | Qt::Key_G),
                                          this, &Window::ShowGrep));
        Register("goToLine", search->addAction(tr("Go to &Line…"), QKeySequence(Qt::CTRL | Qt::Key_J),
                                              this, &Window::ShowGoToLine));
        auto* macro = menuBar()->addMenu(tr("&Macro"));
        beginMacroAction_ = macro->addAction(tr("Start Recording"), this, &Window::StartMacro);
        stopMacroAction_ = macro->addAction(tr("Stop Recording"), this, &Window::StopMacro);
        playMacroAction_ = macro->addAction(tr("Replay Recorded Edits"), this, &Window::ReplayMacro);
        Register("macroStart", beginMacroAction_);
        Register("macroStop", stopMacroAction_);
        Register("macroReplay", playMacroAction_);
        UpdateMacroActions();
        auto* view = menuBar()->addMenu(tr("&View"));
        lineNumbersAction_ = view->addAction(tr("Show &Line Numbers"));
        lineNumbersAction_->setCheckable(true);
        lineNumbersAction_->setChecked(settings_.value("view/lineNumbers", true).toBool());
        connect(lineNumbersAction_, &QAction::toggled, this, [this](bool visible) {
            settings_.setValue("view/lineNumbers", visible);
            for (int tab = 0; tab < tabs_->count(); ++tab)
                static_cast<Editor*>(tabs_->widget(tab))->SetLineNumbers(visible);
        });
        Register("lineNumbers", lineNumbersAction_);
        wrapAction_ = view->addAction(tr("Wrap Long Lines"));
        wrapAction_->setCheckable(true);
        wrapAction_->setChecked(settings_.value("view/wrap", false).toBool());
        connect(wrapAction_, &QAction::toggled, this, [this](bool enabled) {
            settings_.setValue("view/wrap", enabled);
            for (int i = 0; i < tabs_->count(); ++i)
                static_cast<Editor*>(tabs_->widget(i))->SetWrap(enabled);
        });
        Register("wrap", wrapAction_);
        auto* syntax = view->addAction(tr("Syntax Highlighting"));
        syntax->setCheckable(true);
        syntax->setChecked(settings_.value("view/highlightEnabled", true).toBool());
        connect(syntax, &QAction::toggled, this, [this](bool enabled) {
            settings_.setValue("view/highlightEnabled", enabled);
            for (int i = 0; i < tabs_->count(); ++i)
                static_cast<Editor*>(tabs_->widget(i))->SetHighlight(enabled);
        });
        syntaxAction_ = syntax;
        Register("syntax", syntax);
        Register("syntaxColors", view->addAction(tr("Syntax Colors…"), this, &Window::ConfigureSyntaxColors));
        markdownPreviewAction_ = view->addAction(tr("Show Markdown Preview"), this, [this] {
            if (tabs_->currentWidget())
                ShowMarkdownPreview(Current());
        });
        Register("markdownPreview", markdownPreviewAction_);
        auto* toolbarVisible = view->addAction(tr("Show Toolbar"));
        toolbarVisible->setCheckable(true);
        toolbarVisible->setChecked(settings_.value("view/toolbar", true).toBool());
        auto* statusVisible = view->addAction(tr("Show Status Bar"));
        statusVisible->setCheckable(true);
        statusVisible->setChecked(settings_.value("view/statusBar", true).toBool());
        Register("toolBar", toolbarVisible);
        Register("statusBar", statusVisible);
        BuildToolBar(toolbarVisible);
        positionStatus_ = new QLabel(this);
        positionStatus_->setObjectName(QStringLiteral("documentPosition"));
        statusBar()->addPermanentWidget(positionStatus_);
        statusBar()->setVisible(statusVisible->isChecked());
        connect(statusVisible, &QAction::toggled, this, [this](bool visible) {
            settings_.setValue("view/statusBar", visible);
            statusBar()->setVisible(visible);
        });
        connect(tabs_, &QTabWidget::currentChanged, this, [this] { UpdateDocumentStatus(); });
        view->addSeparator();
        auto* preferences = view->addAction(tr("Preferences…"), QKeySequence::Preferences,
                                            this, &Window::ShowPreferences);
        preferences->setMenuRole(QAction::NoRole);
        Register("preferences", preferences);
        auto* keys = view->addAction(tr("Configure Function Keys…"), this, &Window::ConfigureKeys);
        keys->setMenuRole(QAction::NoRole);
        auto* language = view->addMenu(tr("Menu Language"));
        auto* languages = new QActionGroup(language);
        for (const auto& pair : {std::pair{"ja", "日本語"}, std::pair{"en", "English"}}) {
            auto* choice = language->addAction(QString::fromUtf8(pair.second));
            choice->setCheckable(true);
            const auto code = QString::fromLatin1(pair.first);
            choice->setChecked(settings_.value("view/language", "ja") == code);
            languages->addAction(choice);
            languageActions_.insert(code, choice);
            connect(choice, &QAction::triggered, this, [this, code] {
                SetLanguage(code);
            });
        }
        helpMenu_ = new QMenu(tr("&Help"), this);
        auto* about = helpMenu_->addAction(tr("About Lilac Editor"), this, &Window::ShowAbout);
        about->setMenuRole(QAction::AboutRole);
        helpMenu_->addAction(tr("Check for Updates"), this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/tomorrow56/Lilac-Editor-for-Mac/releases")));
        })->setMenuRole(QAction::NoRole);
#ifdef Q_OS_MAC
        if (QApplication::platformName() == QStringLiteral("cocoa"))
            QCoreApplication::installTranslator(&macMenuTranslator_);
        else
#endif
            menuBar()->addMenu(helpMenu_);
        UpdateMenuLanguage(settings_.value("view/language", "ja") == QStringLiteral("ja"));
        ApplyFunctionKeys();
#ifdef Q_OS_MAC
        if (QApplication::platformName() == QStringLiteral("cocoa"))
            CreateMacMenuBar();
#endif
        NewTab();
        startupTab_ = &Current();
        connect(startupTab_, &Editor::textChanged, this, [this] { startupTab_.clear(); });
    }

    void OpenFiles(const QStringList& paths)
    {
        const QPointer<Editor> blank = tabs_->count() == 1 && startupTab_ && !startupTab_->Modified()
            && startupTab_->Path().isEmpty() ? startupTab_ : nullptr;
        for (const auto& path : paths)
            OpenFile(QFileInfo(path).absoluteFilePath());
        if (blank && tabs_->count() > 1)
            CloseTab(tabs_->indexOf(blank));
    }

    bool TriggerFunctionSlot(int slot)
    {
        if (!isActiveWindow() || QApplication::activeModalWidget() || QApplication::activePopupWidget())
            return false;
        auto* action = alternateActions_.at(slot - 1);
        if (!action || !action->isEnabled())
            return false;
        action->trigger();
        return true;
    }

#ifdef Q_OS_MAC
    bool TriggerMacShortcut(QKeyCombination key)
    {
        if (QApplication::activePopupWidget())
            return false;
        const QKeySequence sequence(key);
        const auto matches = [&sequence](QKeySequence::StandardKey standard) {
            return QKeySequence::keyBindings(standard).contains(sequence);
        };
        auto* focus = QApplication::focusWidget();
        if (qobject_cast<QLineEdit*>(focus) || qobject_cast<QTextEdit*>(focus)) {
            for (const auto standard : {QKeySequence::Cut, QKeySequence::Copy, QKeySequence::Paste,
                                        QKeySequence::Undo, QKeySequence::Redo, QKeySequence::SelectAll}) {
                if (matches(standard)) {
                    QKeyEvent event(QEvent::KeyPress, key.key(), key.keyboardModifiers());
                    QApplication::sendEvent(focus, &event);
                    return event.isAccepted();
                }
            }
        }
        if (!isActiveWindow() || QApplication::activeModalWidget() || !tabs_->currentWidget())
            return false;
        if (matches(QKeySequence::Quit)) {
            close();
            return true;
        }
        QAction* matched = nullptr;
        for (const auto& command : commands_) {
            if (!command.action->isEnabled() || !command.action->isVisible() ||
                !command.action->shortcuts().contains(sequence))
                continue;
            if (matched)
                return false;
            matched = command.action;
        }
        if (!matched)
            return false;
        matched->trigger();
        return true;
    }
#endif

    bool SmokeTest(const QStringList& startupPaths)
    {
        if (!startupPaths.isEmpty()) {
            if (tabs_->count() != startupPaths.size())
                return FailFileTest("files passed as command-line arguments replace the initial blank tab", {});
            for (int i = 0; i < tabs_->count(); ++i) {
                const auto* editor = static_cast<Editor*>(tabs_->widget(i));
                if (QFileInfo(editor->Path()) != QFileInfo(startupPaths.at(i)))
                    return FailFileTest("command-line file opens in order", editor->Path());
            }
            NewTab();
            for (qsizetype i = 0; i < startupPaths.size(); ++i)
                CloseTab(0);
            recentFiles_.clear();
            RefreshRecentMenu(settings_.value("view/language", "ja") == QStringLiteral("ja"));
        }
        if (!PlainTextClipboardSmokeTest())
            return false;
#ifdef Q_OS_MAC
        if (!TestMacFunctionKeyMapping())
            return FailFileTest("native mapping for Japanese kana key events", {});
        if (!MacShortcutSmokeTest())
            return false;
#endif
        QList<QKeySequence> bindings(commands_.size());
        bindings[0] = AlternateFunctionKey(1);
        if (ShortcutError(bindings).isEmpty())
            return FailFileTest("reserved function shortcut", {});
        bindings[0] = QKeySequence(Qt::ControlModifier | Qt::ShiftModifier | Qt::Key_U);
        bindings[1] = bindings[0];
        if (ShortcutError(bindings).isEmpty())
            return FailFileTest("duplicate custom shortcut", {});
        bindings[1] = {};
        if (!ShortcutError(bindings).isEmpty())
            return FailFileTest("valid custom shortcut", {});
        bool preferencesVisible = false;
        QTimer::singleShot(0, this, [&] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                const auto* pages = dialog->findChild<QTabWidget*>();
                const auto* table = dialog->findChild<QTableWidget*>();
                preferencesVisible = pages && pages->count() == 2 && table &&
                    table->rowCount() == commands_.size() && qobject_cast<QKeySequenceEdit*>(table->cellWidget(0, 2));
                dialog->reject();
            }
        });
        ShowPreferences();
        if (!preferencesVisible)
            return FailFileTest("preferences pages and shortcut editor", {});
        Editor metrics;
        metrics.SetEditorMetrics(18, 8);
        if (metrics.font().pointSize() != 18 ||
            !qFuzzyCompare(metrics.tabStopDistance(), QFontMetricsF(metrics.font()).horizontalAdvance(u' ') * 8))
            return FailFileTest("font size and tab width settings", {});
        QApplication::processEvents();
        if (menuBar()->isNativeMenuBar() || !menuBar()->isVisible() ||
            menuBar()->geometry().bottom() >= tabs_->geometry().top())
            return FailFileTest("menu bar is inside the window above tabs", {});
#ifdef Q_OS_MAC
        if (QApplication::platformName() == QStringLiteral("cocoa")) {
            if (!nativeMenu_ || !nativeMenu_->isNativeMenuBar() ||
                nativeMenu_->actions().size() != menuBar()->actions().size() + 1 ||
                menuBar()->actions().contains(helpMenu_->menuAction()))
                return FailFileTest("both native and window menu bars", {});
            const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
            raise();
            activateWindow();
            QApplication::processEvents();
            if (!HasNativeMenuItem(japanese ? QStringLiteral("編集") : QStringLiteral("Edit"),
                                   japanese ? QStringLiteral("絵文字と記号…") : QStringLiteral("Emoji & Symbols…")))
                return FailFileTest("macOS Emoji & Symbols menu item", {});
            if (!MacAboutMenuIsFirst(japanese ? QStringLiteral("Lilac Editorについて") : QStringLiteral("About Lilac Editor")) ||
                !HasNativeMenuItem(japanese ? QStringLiteral("ヘルプ") : QStringLiteral("Help"),
                                   japanese ? QStringLiteral("アップデートを確認") : QStringLiteral("Check for Updates")))
                return FailFileTest("macOS About and update menu items", {});
            if (HasMacWritingToolsAPI() &&
                !HasNativeMenuItem(japanese ? QStringLiteral("編集") : QStringLiteral("Edit"),
                                   japanese ? QStringLiteral("文章作成ツール…") : QStringLiteral("Writing Tools…")))
                return FailFileTest("macOS Edit menu", {});
            if (!TestMacWritingToolsPanel())
                return FailFileTest("Writing Tools text panel", {});
            if (HasMacWritingToolsAPI() && !WritingToolsContextMenuSmokeTest(japanese))
                return FailFileTest("Writing Tools context action appears for selected text", {});
        }
#endif
        if (!InterfaceSmokeTest())
            return false;
        auto& first = Current();
        first.SetLineNumbers(false);
        if (first.HasLineNumbers())
            return false;
        first.SetLineNumbers(true);
        if (!first.HasLineNumbers())
            return false;
        ApplyFunctionKeys(20, QStringLiteral("save"));
        const auto save = std::find_if(commands_.begin(), commands_.end(), [](const Command& command) {
            return command.id == QStringLiteral("save");
        });
        if (save == commands_.end() || alternateActions_.at(19) != save->action)
            return false;
        ApplyFunctionKeys();
        first.insertPlainText(QStringLiteral("桜\nABC"));
        if (!first.Modified() || first.toPlainText() != QStringLiteral("桜\nABC"))
            return false;
        first.UndoEdit();
        if (first.Modified() || !first.toPlainText().isEmpty())
            return false;
        first.RedoEdit();
        if (first.toPlainText() != QStringLiteral("桜\nABC"))
            return false;
        auto range = first.textCursor();
        range.setPosition(0);
        range.setPosition(2, QTextCursor::KeepAnchor);
        range.removeSelectedText();
        if (first.toPlainText() != QStringLiteral("ABC"))
            return false;
        first.UndoEdit();
        if (first.toPlainText() != QStringLiteral("桜\nABC"))
            return false;

        NewTab();
        auto& second = Current();
        if (&first == &second || second.Modified())
            return false;
        QInputMethodEvent composition(QStringLiteral("さくら"), {});
        QApplication::sendEvent(&second, &composition);
        if (second.Modified())
            return false;
        QInputMethodEvent commit;
        commit.setCommitString(QStringLiteral("桜🌸"));
        QApplication::sendEvent(&second, &commit);
        if (!second.Modified() || second.toPlainText() != QStringLiteral("桜🌸"))
            return false;
        second.UndoEdit();
        if (second.Modified() || !second.toPlainText().isEmpty())
            return false;
        CloseTab(tabs_->currentIndex());
        if (&Current() != &first || first.toPlainText() != QStringLiteral("桜\nABC") ||
            !MacroSmokeTest() || !RecentFilesSmokeTest() || !GrepFolderSmokeTest() || !RectangleSmokeTest() ||
            !EncodingSmokeTest() || !SearchSmokeTest() || !FileSmokeTest() || !MarkdownSmokeTest() ||
            !FileOpeningSmokeTest())
            return false;
        for (int index = tabs_->count() - 1; index >= 0; --index) {
            if (tabs_->widget(index) != &first)
                CloseTab(index);
        }
        if (tabs_->count() != 1 || tabs_->currentWidget() != &first)
            return FailFileTest("one tab remains before testing application exit", QString::number(tabs_->count()));
        first.SetGeneratedText({});
        ShowMarkdownPreview(first);
        CloseTab(tabs_->currentIndex());
        return (tabs_->count() == 0 && !isVisible()) ||
            FailFileTest("last tab closes the editor and its preview", QString::number(tabs_->count()));
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if ((watched != tabs_ && watched != tabs_->tabBar()) ||
            (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove && event->type() != QEvent::Drop))
            return QMainWindow::eventFilter(watched, event);

        auto* drop = static_cast<QDropEvent*>(event);
        const auto strip = tabs_->tabBar()->geometry();
        const int y = drop->position().toPoint().y();
        if (watched == tabs_ && (y < strip.top() || y > strip.bottom()))
            return false;

        QStringList paths;
        for (const auto& url : drop->mimeData()->urls()) {
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
                paths.append(url.toLocalFile());
        }
        if (paths.isEmpty())
            return false;
        drop->acceptProposedAction();
        if (event->type() == QEvent::Drop)
            OpenFiles(paths);
        return true;
    }

    void closeEvent(QCloseEvent* event) override
    {
        for (int i = 0; i < tabs_->count(); ++i) {
            if (!ConfirmClose(*static_cast<Editor*>(tabs_->widget(i)))) {
                event->ignore();
                return;
            }
        }
        event->accept();
    }

private:
    void ShowAbout()
    {
#ifdef Q_OS_MAC
        if (QApplication::platformName() == QStringLiteral("cocoa")) {
            ShowMacAboutPanel(QCoreApplication::applicationVersion());
            return;
        }
#endif
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        QMessageBox::about(this,
            japanese ? QStringLiteral("Lilac Editorについて") : tr("About Lilac Editor"),
            (japanese ? QStringLiteral("バージョン %1") : tr("Version %1")).arg(QCoreApplication::applicationVersion()));
    }

    bool FileOpeningSmokeTest()
    {
        QTemporaryDir directory;
        const auto finderPath = directory.filePath(QStringLiteral("Finder の文書.md"));
        const auto dropPath = directory.filePath(QStringLiteral("ドロップ.txt"));
        const auto write = [](const QString& path, const QByteArray& contents) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
        };
        if (!directory.isValid() || !write(finderPath, QByteArray("# Finder")) || !write(dropPath, QByteArray("\x8d\xf7")))
            return FailFileTest("file open fixtures", {});

        const int before = tabs_->count();
        QFileOpenEvent finderEvent(QUrl::fromLocalFile(finderPath));
        QApplication::sendEvent(qApp, &finderEvent);
        QApplication::processEvents();
        if (tabs_->count() != before + 1 || Current().Path() != finderPath ||
            Current().toPlainText() != QStringLiteral("# Finder"))
            return FailFileTest("macOS file-open event", {});

        QMimeData files;
        files.setUrls({QUrl::fromLocalFile(finderPath), QUrl::fromLocalFile(directory.path()),
                       QUrl::fromLocalFile(dropPath)});
        auto* tabBar = tabs_->tabBar();
        const auto point = tabBar->tabRect(tabs_->currentIndex()).center();
        QDragEnterEvent enter(point, Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tabBar, &enter);
        QDropEvent drop(point, Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tabBar, &drop);
        if (!enter.isAccepted() || !drop.isAccepted() || tabs_->count() != before + 2 ||
            Current().Path() != dropPath || Current().toPlainText() != QStringLiteral("桜") ||
            Current().DiskEncoding() != Encoding::Cp932)
            return FailFileTest("tab drop opens files once and detects their encoding", {});
        CloseTab(tabs_->currentIndex());
        OpenFiles({finderPath});
        CloseTab(tabs_->currentIndex());
        return true;
    }

#ifdef Q_OS_MAC
    bool WritingToolsContextMenuSmokeTest(bool japanese)
    {
        Editor editor;
        editor.SetGeneratedText(QStringLiteral("選択した文章"));
        editor.show();
        const auto title = japanese ? QStringLiteral("文章作成ツール…") : QStringLiteral("Writing Tools…");
        for (const bool selected : {false, true}) {
            if (selected)
                editor.selectAll();
            bool menuOpened = false;
            bool found = false;
            QTimer::singleShot(0, &editor, [&] {
                if (auto* menu = editor.findChild<QMenu*>()) {
                    menuOpened = true;
                    for (auto* action : menu->actions())
                        found |= action->text() == title && action->isEnabled();
                    menu->hide();
                }
            });
            const auto point = editor.cursorRect().center();
            QContextMenuEvent event(QContextMenuEvent::Mouse, point, editor.viewport()->mapToGlobal(point));
            QApplication::sendEvent(editor.viewport(), &event);
            if (!menuOpened || found != selected)
                return false;
        }
        return editor.textCursor().selectedText() == QStringLiteral("選択した文章");
    }

    bool MacShortcutSmokeTest()
    {
        // The smoke test may run without the app being foregrounded by macOS.
        QT_WARNING_PUSH
        QT_WARNING_DISABLE_DEPRECATED
        QApplication::setActiveWindow(this);
        QT_WARNING_POP
        for (const bool kana : {false, true}) {
            if (!MacShortcutInputSmokeTest(kana))
                return false;
        }
        recentFiles_.clear();
        RefreshRecentMenu(settings_.value("view/language", "ja") == QStringLiteral("ja"));
        return true;
    }

    bool MacShortcutInputSmokeTest(bool kana)
    {
        bool findOpened = false;
        QTimer::singleShot(0, this, [&] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
                findOpened = dialog->windowTitle() == (japanese ? QStringLiteral("検索") : QStringLiteral("Find"));
                dialog->reject();
            }
        });
        if (!TestDispatchMacShortcut(Qt::Key_F, false, kana) || !findOpened)
            return FailFileTest("Command+F opens Find", kana ? QStringLiteral("kana") : QStringLiteral("ASCII"));

        const auto command = [kana](Qt::Key key, bool shifted = false) {
            return TestDispatchMacShortcut(key, shifted, kana);
        };
        const int tabsBefore = tabs_->count();
        if (!command(Qt::Key_N) || tabs_->count() != tabsBefore + 1)
            return FailFileTest("Command+N opens a new tab", {});
        auto& editor = Current();
        const auto original = QStringLiteral("かな入力");
        editor.SetGeneratedText(original);
        const bool editorShortcuts = command(Qt::Key_A) && command(Qt::Key_C) &&
            QApplication::clipboard()->text() == original && command(Qt::Key_X) &&
            editor.toPlainText().isEmpty() && command(Qt::Key_V) && editor.toPlainText() == original &&
            command(Qt::Key_Z) && editor.toPlainText().isEmpty() &&
            command(Qt::Key_Z, true) && editor.toPlainText() == original;
        searchBox_->setText(QStringLiteral("検索欄"));
        searchBox_->setFocus();
        const bool searchShortcuts = command(Qt::Key_A) && command(Qt::Key_C) &&
            QApplication::clipboard()->text() == QStringLiteral("検索欄");
        searchBox_->clear();
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("shortcut.txt"));
        QString error;
        if (!directory.isValid() || !editor.Save(path, error))
            return FailFileTest("save shortcut fixture", error);
        editor.setFocus();
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText(QStringLiteral("!"));
        QFile file(path);
        const bool saveShortcut = command(Qt::Key_S) && !editor.Modified() &&
            file.open(QIODevice::ReadOnly) && file.readAll() == (original + u'!').toUtf8();
        if (!saveShortcut)
            editor.SetGeneratedText({});
        const bool closeShortcut = command(Qt::Key_W) && tabs_->count() == tabsBefore;
        return (editorShortcuts && searchShortcuts && saveShortcut && closeShortcut) ||
            FailFileTest("editing, search-field focus, save and close shortcuts",
                         kana ? QStringLiteral("kana") : QStringLiteral("ASCII"));
    }
#endif

    bool PlainTextClipboardSmokeTest()
    {
        Editor editor;
        const auto markdown = QStringLiteral("# 見出し\n\n**本文**\u00a0🌸\n");
        editor.SetGeneratedText(markdown);
        editor.selectAll();
        editor.copy();
        const auto* clipboard = QApplication::clipboard()->mimeData();
        if (!clipboard || clipboard->text() != markdown ||
            clipboard->formats() != QStringList{QStringLiteral("text/plain")}) {
            return FailFileTest("Markdown copies as plain text only",
                                clipboard ? clipboard->formats().join(u',') : QString{});
        }
        editor.cut();
        if (!editor.toPlainText().isEmpty() || QApplication::clipboard()->text() != markdown)
            return FailFileTest("cut copies the original Markdown text", {});
        editor.UndoEdit();
        if (!editor.toPlainText().startsWith(QStringLiteral("# 見出し")))
            return FailFileTest("undo restores the cut text", {});
        return true;
    }

    bool InterfaceSmokeTest()
    {
        for (const bool japanese : {true, false}) {
            UpdateMenuLanguage(japanese);
            const auto title = japanese ? QStringLiteral("表示") : QStringLiteral("&View");
            const auto label = japanese ? QStringLiteral("ファンクションキー設定…") :
                                          QStringLiteral("Configure Function Keys…");
            bool visible = false;
            for (const auto* action : menuBar()->actions()) {
                if (action->text() != title || !action->menu())
                    continue;
                for (const auto* entry : action->menu()->actions()) {
                    if (entry->text() == label && entry->isVisible() && entry->menuRole() == QAction::NoRole)
                        visible = true;
                }
            }
            if (!visible)
                return FailFileTest("visible function-key menu in both languages", label);
        }
        UpdateMenuLanguage(settings_.value("view/language", "ja") == QStringLiteral("ja"));

        rectangleAction_->trigger();
        if (!rectangleAction_->isChecked() || !Current().RectangleMode() || QApplication::activeModalWidget())
            return FailFileTest("rectangle command enables mouse selection", {});
        rectangleAction_->trigger();
        if (Current().RectangleMode())
            return FailFileTest("rectangle command restores normal selection", {});

        Editor editor;
        editor.SetRectangleMode(true);
        editor.setFont(QFont(QStringLiteral("Menlo"), 12));
        editor.resize(250, 160);
        editor.show();
        editor.insertPlainText(QStringLiteral("abc\nxyz"));
        QApplication::processEvents();
        const auto pointAt = [&](int offset) {
            QTextCursor cursor(editor.document());
            cursor.setPosition(offset);
            return QPointF(editor.cursorRect(cursor).topLeft() + QPoint(0, 3));
        };
        const auto start = pointAt(1);
        const auto end = pointAt(6);
        const auto drag = [&](QEvent::Type type, const QPointF& point, Qt::MouseButton changed,
                              Qt::MouseButtons held) {
            QMouseEvent event(type, point, editor.viewport()->mapToGlobal(point.toPoint()),
                              changed, held, Qt::NoModifier);
            QApplication::sendEvent(editor.viewport(), &event);
        };
        drag(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        drag(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
        drag(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
        const auto rectangle = editor.DragRectangle();
        if (!rectangle || rectangle->firstLine != 1 || rectangle->lastLine != 2 ||
            rectangle->left != 2 || rectangle->right != 3)
            return FailFileTest("mouse drag rectangle", {});
        QKeyEvent command(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
        QApplication::sendEvent(&editor, &command);
        if (!editor.DragRectangle())
            return FailFileTest("Command key preserves rectangle", {});
        const auto endOnScreen = editor.viewport()->mapToGlobal(end.toPoint());
        QMouseEvent rightPress(QEvent::MouseButtonPress, end, endOnScreen,
                               Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QApplication::sendEvent(editor.viewport(), &rightPress);
        QContextMenuEvent context(QContextMenuEvent::Mouse, end.toPoint(), endOnScreen);
        const bool isolatedClipboard = QApplication::platformName() == QStringLiteral("offscreen");
        bool menuPreservedSelection = false;
        QTimer::singleShot(0, &editor, [&] {
            auto* menu = editor.findChild<QMenu*>();
            menuPreservedSelection = menu && menu->actions().size() == 4 && editor.DragRectangle().has_value();
            if (!menu)
                return;
            if (isolatedClipboard && menuPreservedSelection) {
                menu->setActiveAction(menu->actions().at(1));
                QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &activate);
            } else {
                menu->hide();
            }
        });
        QApplication::sendEvent(editor.viewport(), &context);
        if (!menuPreservedSelection || !editor.DragRectangle())
            return FailFileTest("right-click menu preserves rectangle", {});
        if (isolatedClipboard) {
            const auto copied = QApplication::clipboard()->text();
            Editor target;
            target.SetRectangleMode(true);
            target.show();
            QApplication::processEvents();
            const QPoint click = target.cursorRect().topLeft() + QPoint(0, 3);
            const auto screen = target.viewport()->mapToGlobal(click);
            QMouseEvent clickPress(QEvent::MouseButtonPress, click, screen,
                                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent clickRelease(QEvent::MouseButtonRelease, click, screen,
                                     Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target.viewport(), &clickPress);
            QApplication::sendEvent(target.viewport(), &clickRelease);
            if (target.DragRectangle())
                return FailFileTest("single click places caret in rectangle mode", {});
            bool pasteMenuAvailable = false;
            QTimer::singleShot(0, &target, [&] {
                if (auto* menu = target.findChild<QMenu*>()) {
                    auto* paste = menu->actions().at(2);
                    const auto language = settings_.value("view/language", "ja").toString();
                    pasteMenuAvailable = paste->isEnabled() &&
                        paste->text() == (language == QStringLiteral("ja") ? QStringLiteral("貼り付け")
                                                                         : QStringLiteral("Paste"));
                    if (!pasteMenuAvailable) {
                        menu->hide();
                        return;
                    }
                    menu->setActiveAction(paste);
                    QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QApplication::sendEvent(menu, &activate);
                }
            });
            QContextMenuEvent pasteContext(QContextMenuEvent::Mouse, click, screen);
            QApplication::sendEvent(target.viewport(), &pasteContext);
            if (!pasteMenuAvailable || copied != QStringLiteral("b\ny") || target.toPlainText() != copied)
                return FailFileTest("right-click copy and paste at a clicked caret", copied);
        }
        QKeyEvent replace(QEvent::KeyPress, Qt::Key_Exclam, Qt::NoModifier, QStringLiteral("!"));
        QApplication::sendEvent(&editor, &replace);
        if (editor.toPlainText() != QStringLiteral("a!c\nx!z"))
            return FailFileTest("mouse rectangle replacement", {});
        editor.UndoEdit();
        if (editor.toPlainText() != QStringLiteral("abc\nxyz"))
            return FailFileTest("mouse rectangle undo", {});

        const QString longLine = QString(18, u'a') + u' ' + QString(21, u'b') + u' ' + QString(110, u'c');
        editor.setPlainText(longLine);
        editor.SetWrap(true);
        QApplication::processEvents();
        if (!editor.IsWrapped() || editor.document()->firstBlock().layout()->lineCount() < 2 ||
            editor.document()->firstBlock().layout()->lineAt(0).textLength() <= 19)
            return FailFileTest("wrapped long line", {});
        editor.SetWrap(false);
        QApplication::processEvents();
        return !editor.IsWrapped() && editor.document()->firstBlock().layout()->lineCount() == 1 &&
            editor.toPlainText() == longLine;
    }

#ifdef Q_OS_MAC
    void MirrorMenu(const QMenu* source, QMenu* target)
    {
        const auto refreshTitle = [source, target] { target->setTitle(source->title()); };
        refreshTitle();
        connect(source->menuAction(), &QAction::changed, target, refreshTitle);
        for (auto* item : source->actions()) {
            if (auto* submenu = item->menu()) {
                MirrorMenu(submenu, target->addMenu(QString()));
                continue;
            }
            if (item->isSeparator()) {
                target->addSeparator();
                continue;
            }
            auto* mirror = target->addAction(item->text());
            const auto original = item->property("englishLabel").toString();
            if (original == QStringLiteral("&Quit"))
                mirror->setMenuRole(QAction::QuitRole);
            else if (original == QStringLiteral("Preferences…"))
                mirror->setMenuRole(QAction::PreferencesRole);
            else if (item->menuRole() == QAction::AboutRole)
                mirror->setMenuRole(QAction::AboutRole);
            else
                mirror->setMenuRole(QAction::NoRole);
            const auto sync = [item, mirror] {
                mirror->setText(item->text());
                mirror->setCheckable(item->isCheckable());
                mirror->setChecked(item->isChecked());
                mirror->setEnabled(item->isEnabled());
                mirror->setVisible(item->isVisible());
            };
            sync();
            connect(item, &QAction::changed, mirror, sync);
            connect(mirror, &QAction::triggered, item, [item, sync] {
                item->trigger();
                sync();
            });
        }
    }

    void CreateMacMenuBar()
    {
        nativeMenu_ = std::make_unique<QMenuBar>();
        nativeMenu_->setNativeMenuBar(true);
        for (const auto* action : menuBar()->actions()) {
            if (const auto* source = action->menu())
                MirrorMenu(source, nativeMenu_->addMenu(QString()));
        }
        MirrorMenu(helpMenu_, nativeMenu_->addMenu(QString()));
    }

#endif

    void UpdateMacroActions()
    {
        beginMacroAction_->setEnabled(!recordingEditor_);
        stopMacroAction_->setEnabled(recordingEditor_ != nullptr);
        playMacroAction_->setEnabled(!recordingEditor_ && !macro_.edits.empty());
    }

    void StartMacro()
    {
        if (recordingEditor_)
            return;
        recordingEditor_ = &Current();
        recordingEditor_->BeginMacro();
        UpdateMacroActions();
        UpdateRectangleStatus();
    }

    void StopMacro()
    {
        if (!recordingEditor_)
            return;
        auto recorded = recordingEditor_->EndMacro();
        recordingEditor_ = nullptr;
        if (!recorded.edits.empty())
            macro_ = std::move(recorded);
        UpdateMacroActions();
        UpdateRectangleStatus();
    }

    void ReplayMacro()
    {
        if (!Current().PlayMacro(macro_)) {
            const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
            QMessageBox::information(this, japanese ? QStringLiteral("マクロ") : QStringLiteral("Macro"),
                japanese ? QStringLiteral("この位置では記録した編集を再生できません。")
                         : QStringLiteral("The recorded edits cannot be replayed at this position."));
        }
    }

    void SetLanguage(const QString& code)
    {
        settings_.setValue("view/language", code);
        if (auto* action = languageActions_.value(code))
            action->setChecked(true);
        UpdateMenuLanguage(code == QStringLiteral("ja"));
        UpdateRectangleStatus();
    }

    int DefaultFontSize() const
    {
        return std::max(8, QFontDatabase::systemFont(QFontDatabase::FixedFont).pointSize());
    }

    void ApplyEditorMetrics(Editor& editor)
    {
        editor.SetEditorMetrics(std::clamp(settings_.value("editor/fontSize", DefaultFontSize()).toInt(), 8, 36),
                                std::clamp(settings_.value("editor/tabWidth", 4).toInt(), 1, 16));
    }

    void UpdateRectangleStatus()
    {
        if (recordingEditor_) {
            statusBar()->show();
            statusBar()->showMessage(settings_.value("view/language", "ja") == QStringLiteral("ja")
                ? QStringLiteral("編集中のタブでマクロを記録しています")
                : QStringLiteral("Recording edits in the source tab"));
            return;
        }
        if (!rectangleAction_->isChecked()) {
            statusBar()->clearMessage();
            statusBar()->setVisible(settings_.value("view/statusBar", true).toBool());
            return;
        }
        statusBar()->show();
        statusBar()->showMessage(settings_.value("view/language", "ja") == QStringLiteral("ja")
            ? QStringLiteral("矩形選択モード：本文をドラッグして範囲を選択")
            : QStringLiteral("Rectangle selection: drag in the text to select a range"));
    }

    void UpdateMenuLanguage(bool japanese)
    {
#ifdef Q_OS_MAC
        macMenuTranslator_.japanese = japanese;
#endif
        static const QHash<QString, QString> labels{
            {"&File","ファイル"},{"&Edit","編集"},{"&Search","検索"},{"&View","表示"},{"&Macro","マクロ"},
            {"&Help","ヘルプ"},{"About Lilac Editor","Lilac Editorについて"},{"Check for Updates","アップデートを確認"},
            {"Start Recording","記録を開始"},{"Stop Recording","記録を停止"},
            {"Replay Recorded Edits","記録した編集を再生"},
            {"&New Tab","新しいタブ"},{"&Open…","開く…"},
            {"Recently Opened Files","最近開いたファイル"},{"Change Save Encoding","保存文字コードを変更"},
            {"&Save","保存"},{"Save &As…","別名で保存…"},{"&Close Tab","タブを閉じる"},
            {"&Undo","元に戻す"},{"&Redo","やり直す"},{"Cu&t","切り取り"},{"&Copy","コピー"},
            {"&Paste","貼り付け"},{"Select All","すべて選択"},{"Mouse Rectangle Selection","マウスで矩形選択"},
            {"Rectangle by Line and Column…","矩形範囲を数値で指定…"},
            {"&Find…","検索…"},{"Find &Next","次を検索"},{"Find &Previous","前を検索"},
            {"&Replace…","置換…"},{"Return to Search Start","検索開始位置へ戻る"},{"Go to &Line…","指定行へジャンプ…"},{"&Grep…","Grep…"},
            {"Show Toolbar","ツールバーを表示"},{"Show Status Bar","ステータスバーを表示"},
            {"Show &Line Numbers","行番号を表示"},{"Wrap Long Lines","長い行を折り返す"},
            {"Syntax Highlighting","シンタックスハイライト"},{"Configure Function Keys…","ファンクションキー設定…"},
            {"Menu Language","メニュー言語"},{"Preferences…","設定…"},
            {"Writing Tools…","文章作成ツール…"},{"Emoji && Symbols…","絵文字と記号…"},
            {"Syntax Colors…","構文の色設定…"},{"&Quit","終了"},
            {"Show Markdown Preview","Markdownプレビューを表示"}
        };
        for (auto* action : menuBar()->actions()) {
            TranslateAction(action, labels, japanese);
            if (auto* menu = action->menu()) {
                for (auto* item : menu->actions())
                    TranslateAction(item, labels, japanese);
            }
        }
        TranslateAction(helpMenu_->menuAction(), labels, japanese);
        for (auto* item : helpMenu_->actions())
            TranslateAction(item, labels, japanese);
        cp932EncodingAction_->setText(japanese ? EncodingLabel(Encoding::Cp932) : tr("Extended Shift-JIS"));
        RefreshRecentMenu(japanese);
        if (searchBox_)
            searchBox_->setPlaceholderText(japanese ? QStringLiteral("検索文字列") : QStringLiteral("Search"));
        UpdateDocumentStatus();
    }

    static void TranslateAction(QAction* action, const QHash<QString, QString>& labels, bool japanese)
    {
        auto original = action->property("englishLabel");
        if (!original.isValid()) {
            original = action->text();
            action->setProperty("englishLabel", original);
        }
        const auto text = original.toString();
        action->setText(japanese ? labels.value(text, text) : text);
    }

    struct Command {
        QString id;
        QAction* action;
        QList<QKeySequence> standard;
    };

    void Register(const char* id, QAction* action)
    {
        commands_.push_back({QString::fromLatin1(id), action, action->shortcuts()});
    }

    static QString FunctionKeyPath(int key)
    {
        return QStringLiteral("functionKeys/F%1").arg(key);
    }

    static QKeySequence AlternateFunctionKey(int key)
    {
        const int code = key <= 10 ? Qt::Key_0 + key % 10 : Qt::Key_A + key - 11;
#ifdef Q_OS_MAC
        // Qt::MetaModifier is the physical Control key on macOS.
        constexpr auto modifier = Qt::MetaModifier;
#else
        constexpr auto modifier = Qt::ControlModifier;
#endif
        return QKeySequence(QKeyCombination(modifier | Qt::ShiftModifier, static_cast<Qt::Key>(code)));
    }

    void ApplyFunctionKeys(int pendingKey = 0, const QString& pendingCommand = {})
    {
        const bool useFKeys = settings_.value("functionKeys/alsoUseFKeys", false).toBool();
        alternateActions_.fill(nullptr);
        for (const auto& command : commands_) {
            auto keys = command.standard;
            if (useFKeys) {
                for (int key = 1; key <= 20; ++key) {
                    const auto configured = key == pendingKey ? pendingCommand : settings_.value(FunctionKeyPath(key)).toString();
                    if (!configured.isEmpty() && configured != command.id)
                        keys.removeAll(QKeySequence(Qt::Key_F1 + key - 1));
                }
            }
            const auto custom = QKeySequence::fromString(
                settings_.value(QStringLiteral("keyBindings/") + command.id).toString(),
                QKeySequence::PortableText);
            if (!custom.isEmpty() && !keys.contains(custom))
                keys.append(custom);
            for (int key = 1; key <= 20; ++key) {
                const auto id = key == pendingKey ? pendingCommand :
                    settings_.value(FunctionKeyPath(key)).toString();
                if (id != command.id)
                    continue;
                alternateActions_.at(key - 1) = command.action;
#ifdef Q_OS_MAC
                if (QApplication::platformName() != QStringLiteral("cocoa"))
#endif
                    keys.append(AlternateFunctionKey(key));
                if (useFKeys)
                    keys.append(QKeySequence(Qt::Key_F1 + key - 1));
            }
            command.action->setShortcuts(keys);
        }
    }

    QString ShortcutError(const QList<QKeySequence>& custom) const
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        for (int i = 0; i < custom.size(); ++i) {
            const auto& shortcut = custom.at(i);
            if (shortcut.isEmpty())
                continue;
            const auto modifiers = shortcut[0].keyboardModifiers();
            if (shortcut.count() != 1 || !(modifiers & (Qt::ControlModifier | Qt::MetaModifier)))
                return japanese ? QStringLiteral("追加キーには Command または Control を含めてください。")
                                : QStringLiteral("Use a single shortcut containing Command or Control.");
            for (int slot = 1; slot <= 20; ++slot) {
                if (shortcut == AlternateFunctionKey(slot))
                    return japanese ? QStringLiteral("このキーはファンクションキーの代替操作用です。")
                                    : QStringLiteral("This shortcut is reserved for the function-key alternatives.");
            }
            for (int other = 0; other < commands_.size(); ++other) {
                if (other != i && (custom.at(other) == shortcut || commands_.at(other).standard.contains(shortcut)))
                    return japanese ? QStringLiteral("「%1」とキーが重複しています。")
                                          .arg(commands_.at(other).action->text().remove(u'&'))
                                    : QStringLiteral("This shortcut conflicts with %1.")
                                          .arg(commands_.at(other).action->text().remove(u'&'));
            }
            if (QKeySequence::keyBindings(QKeySequence::Quit).contains(shortcut))
                return japanese ? QStringLiteral("このキーはアプリ共通操作に使用されています。")
                                : QStringLiteral("This shortcut is used by a standard app command.");
        }
        return {};
    }

    SyntaxColors ReadSyntaxColors() const
    {
        SyntaxColors colors;
        for (int i = 0; i < TokenCount; ++i)
            colors[i] = QColor(settings_.value(QString::fromLatin1(syntaxColorKeys[i])).toString());
        return colors;
    }

    void ConfigureSyntaxColors()
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto label = [japanese](const char* en, const char* ja) {
            return QString::fromUtf8(japanese ? ja : en);
        };
        QDialog dialog(this);
        dialog.setWindowTitle(label("Syntax Colors", "構文の色設定"));
        QFormLayout layout(&dialog);
        auto colors = ReadSyntaxColors();
        std::array<QPushButton*, TokenCount> swatches{};
        const std::array<QString, TokenCount> names{
            label("Keywords", "キーワード"), label("Numbers", "数値"),
            label("Strings and characters", "文字列・文字"), label("Comments", "コメント")
        };
        const auto update = [&](int i) {
            const auto color = colors[i].isValid() ? colors[i] : DefaultSyntaxColor(i);
            QPixmap swatch(22, 14);
            swatch.fill(color);
            swatches[i]->setIcon(QIcon(swatch));
            swatches[i]->setText(colors[i].isValid() ? color.name().toUpper() : label("Default", "既定色"));
        };
        for (int i = 0; i < TokenCount; ++i) {
            swatches[i] = new QPushButton(&dialog);
            swatches[i]->setAccessibleName(names[i]);
            update(i);
            layout.addRow(names[i], swatches[i]);
            connect(swatches[i], &QPushButton::clicked, &dialog, [&, i] {
                const auto color = QColorDialog::getColor(colors[i].isValid() ? colors[i] : DefaultSyntaxColor(i),
                                                          &dialog, names[i]);
                if (color.isValid()) {
                    colors[i] = color;
                    update(i);
                }
            });
        }
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
        buttons.button(QDialogButtonBox::Ok)->setText(label("Apply", "適用"));
        buttons.button(QDialogButtonBox::Cancel)->setText(label("Cancel", "キャンセル"));
        auto* defaults = buttons.button(QDialogButtonBox::RestoreDefaults);
        defaults->setText(label("Restore defaults", "既定色に戻す"));
        layout.addRow(&buttons);
        connect(defaults, &QPushButton::clicked, &dialog, [&] {
            colors = {};
            for (int i = 0; i < TokenCount; ++i)
                update(i);
        });
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        for (int i = 0; i < TokenCount; ++i) {
            const auto key = QString::fromLatin1(syntaxColorKeys[i]);
            if (colors[i].isValid())
                settings_.setValue(key, colors[i].name());
            else
                settings_.remove(key);
        }
        for (int i = 0; i < tabs_->count(); ++i)
            static_cast<Editor*>(tabs_->widget(i))->SetSyntaxColors(colors);
        syntaxAction_->setChecked(true);
    }

    void ShowPreferences()
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto label = [japanese](const char* en, const char* ja) {
            return QString::fromUtf8(japanese ? ja : en);
        };
        QDialog dialog(this);
        dialog.setWindowTitle(label("Preferences", "設定"));
        dialog.resize(620, 480);
        QVBoxLayout layout(&dialog);
        QTabWidget pages;
        layout.addWidget(&pages, 1);

        QWidget editorPage;
        QFormLayout editorForm(&editorPage);
        QCheckBox numbers, wrap, syntax;
        numbers.setChecked(lineNumbersAction_->isChecked());
        wrap.setChecked(wrapAction_->isChecked());
        syntax.setChecked(syntaxAction_->isChecked());
        QSpinBox size, tabs;
        size.setRange(8, 36);
        size.setValue(settings_.value("editor/fontSize", DefaultFontSize()).toInt());
        tabs.setRange(1, 16);
        tabs.setValue(settings_.value("editor/tabWidth", 4).toInt());
        QComboBox language;
        language.addItem(QStringLiteral("日本語"), QStringLiteral("ja"));
        language.addItem(QStringLiteral("English"), QStringLiteral("en"));
        language.setCurrentIndex(japanese ? 0 : 1);
        editorForm.addRow(label("Menu language", "メニュー言語"), &language);
        editorForm.addRow(label("Show line numbers", "行番号を表示"), &numbers);
        editorForm.addRow(label("Wrap long lines", "長い行を折り返す"), &wrap);
        editorForm.addRow(label("Syntax highlighting", "シンタックスハイライト"), &syntax);
        editorForm.addRow(label("Editor font size (pt)", "本文の文字サイズ（pt）"), &size);
        editorForm.addRow(label("Tab width (columns)", "タブ幅（桁）"), &tabs);
        pages.addTab(&editorPage, label("Editor", "エディタ"));

        QWidget bindingPage;
        QVBoxLayout bindingLayout(&bindingPage);
        QTableWidget bindings(commands_.size(), 3);
        bindings.setHorizontalHeaderLabels({label("Command", "機能"), label("Standard", "標準キー"),
                                             label("Additional shortcut", "追加キー")});
        bindings.setEditTriggers(QAbstractItemView::NoEditTriggers);
        bindings.verticalHeader()->hide();
        bindings.horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        bindings.horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        bindings.horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        QList<QKeySequenceEdit*> editors;
        for (int row = 0; row < commands_.size(); ++row) {
            const auto& command = commands_.at(row);
            const auto name = command.action->text().remove(u'&');
            bindings.setItem(row, 0, new QTableWidgetItem(name));
            bindings.setItem(row, 1, new QTableWidgetItem(
                command.standard.isEmpty() ? QString() : command.standard.first().toString(QKeySequence::NativeText)));
            auto* key = new QKeySequenceEdit(QKeySequence::fromString(
                settings_.value(QStringLiteral("keyBindings/") + command.id).toString(), QKeySequence::PortableText));
            key->setMaximumSequenceLength(1);
            key->setClearButtonEnabled(true);
            key->setAccessibleName(name);
            bindings.setCellWidget(row, 2, key);
            editors.append(key);
        }
        bindings.resizeRowsToContents();
        bindingLayout.addWidget(&bindings);
        QLabel status;
        status.setWordWrap(true);
        bindingLayout.addWidget(&status);
        pages.addTab(&bindingPage, label("Keyboard shortcuts", "キーバインド"));

        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
        buttons.button(QDialogButtonBox::Ok)->setText(label("Apply", "適用"));
        buttons.button(QDialogButtonBox::Cancel)->setText(label("Cancel", "キャンセル"));
        auto* reset = buttons.button(QDialogButtonBox::RestoreDefaults);
        reset->setText(label("Restore defaults on this page", "このページの初期値に戻す"));
        layout.addWidget(&buttons);
        connect(reset, &QPushButton::clicked, &dialog, [&] {
            if (pages.currentWidget() == &bindingPage) {
                for (auto* key : editors)
                    key->clear();
                status.clear();
                return;
            }
            numbers.setChecked(true);
            wrap.setChecked(false);
            syntax.setChecked(false);
            language.setCurrentIndex(0);
            size.setValue(DefaultFontSize());
            tabs.setValue(4);
        });
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
            QList<QKeySequence> custom;
            for (const auto* key : editors)
                custom.append(key->keySequence());
            const auto error = ShortcutError(custom);
            if (!error.isEmpty()) {
                status.setText(error);
                pages.setCurrentWidget(&bindingPage);
                return;
            }
            for (int i = 0; i < commands_.size(); ++i)
                settings_.setValue(QStringLiteral("keyBindings/") + commands_.at(i).id,
                                   custom.at(i).toString(QKeySequence::PortableText));
            settings_.setValue("editor/fontSize", size.value());
            settings_.setValue("editor/tabWidth", tabs.value());
            lineNumbersAction_->setChecked(numbers.isChecked());
            wrapAction_->setChecked(wrap.isChecked());
            syntaxAction_->setChecked(syntax.isChecked());
            SetLanguage(language.currentData().toString());
            for (int i = 0; i < tabs_->count(); ++i)
                ApplyEditorMetrics(*static_cast<Editor*>(tabs_->widget(i)));
            ApplyFunctionKeys();
            dialog.accept();
        });
        dialog.exec();
    }

    void ConfigureKeys()
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto label = [japanese](const char* en, const char* ja) {
            return QString::fromUtf8(japanese ? ja : en);
        };
        QDialog dialog(this);
        dialog.setWindowTitle(label("Configure Function Keys", "ファンクションキー設定"));
        dialog.resize(800, 510);
        QVBoxLayout layout(&dialog);
        QLabel hint(label("Select a key on the left and a command on the right.",
                          "左の一覧でキーを選び、右の一覧で機能を選んでください。"));
        layout.addWidget(&hint);
        auto* columns = new QHBoxLayout;
        layout.addLayout(columns, 1);
        QTableWidget keys(20, 3);
        keys.setHorizontalHeaderLabels({label("Slot", "キー枠"), label("Shortcut", "代替キー"),
                                        label("Assigned command", "割り当て済みの機能")});
        keys.verticalHeader()->hide();
        keys.horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        keys.horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        keys.horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        keys.setSelectionBehavior(QAbstractItemView::SelectRows);
        keys.setSelectionMode(QAbstractItemView::SingleSelection);
        keys.setEditTriggers(QAbstractItemView::NoEditTriggers);
        columns->addWidget(&keys, 2);

        QListWidget commands;
        commands.setAccessibleName(label("Commands", "機能一覧"));
        commands.addItem(label("Unassigned", "未割り当て"));
        commands.item(0)->setData(Qt::UserRole, QString());
        for (const auto& entry : commands_) {
            auto name = entry.action->text();
            commands.addItem(name.remove(QLatin1Char('&')));
            commands.item(commands.count() - 1)->setData(Qt::UserRole, entry.id);
        }
        columns->addWidget(&commands, 1);
        const auto commandRow = [&](const QString& id) {
            for (int row = 0; row < commands.count(); ++row) {
                if (commands.item(row)->data(Qt::UserRole).toString() == id)
                    return row;
            }
            return 0;
        };
        for (int row = 0; row < keys.rowCount(); ++row) {
            const int number = row + 1;
            keys.setItem(row, 0, new QTableWidgetItem(QStringLiteral("F%1").arg(number)));
            keys.setItem(row, 1, new QTableWidgetItem(AlternateFunctionKey(number).toString(QKeySequence::NativeText)));
            const auto id = settings_.value(FunctionKeyPath(number)).toString();
            auto* assignment = new QTableWidgetItem(commands.item(commandRow(id))->text());
            assignment->setData(Qt::UserRole, id);
            keys.setItem(row, 2, assignment);
        }
        connect(&keys, &QTableWidget::currentCellChanged, &dialog, [&](int row) {
            if (row < 0)
                return;
            const QSignalBlocker blocker(&commands);
            commands.setCurrentRow(commandRow(keys.item(row, 2)->data(Qt::UserRole).toString()));
        });
        connect(&commands, &QListWidget::currentRowChanged, &dialog, [&](int row) {
            if (row < 0 || keys.currentRow() < 0)
                return;
            auto* assignment = keys.item(keys.currentRow(), 2);
            assignment->setText(commands.item(row)->text());
            assignment->setData(Qt::UserRole, commands.item(row)->data(Qt::UserRole));
        });

        QCheckBox native(label("Also accept F1–F20 when sent to this app",
                               "アプリに届いた F1〜F20 も使う"));
        native.setChecked(settings_.value("functionKeys/alsoUseFKeys", false).toBool());
        layout.addWidget(&native);
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons.button(QDialogButtonBox::Ok)->setText(label("OK", "設定"));
        buttons.button(QDialogButtonBox::Cancel)->setText(label("Cancel", "キャンセル"));
        layout.addWidget(&buttons);
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        keys.setCurrentCell(0, 0);
        if (dialog.exec() == QDialog::Accepted) {
            for (int row = 0; row < keys.rowCount(); ++row)
                settings_.setValue(FunctionKeyPath(row + 1), keys.item(row, 2)->data(Qt::UserRole));
            settings_.setValue("functionKeys/alsoUseFKeys", native.isChecked());
            ApplyFunctionKeys();
        }
    }

    void ShowRectangle()
    {
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Column Rectangle"));
        QFormLayout layout(&dialog);
        QSpinBox firstLine, lastLine, left, right;
        for (auto* input : {&firstLine, &lastLine}) {
            input->setRange(1, Current().LineCount());
            input->setValue(Current().CurrentLine());
        }
        for (auto* input : {&left, &right})
            input->setRange(1, 1000000);
        QLineEdit replacement;
        QLabel result;
        layout.addRow(tr("First line"), &firstLine);
        layout.addRow(tr("Last line"), &lastLine);
        layout.addRow(tr("Start column"), &left);
        layout.addRow(tr("End column (exclusive)"), &right);
        layout.addRow(tr("Replacement text"), &replacement);
        layout.addRow(&result);
        QDialogButtonBox buttons(QDialogButtonBox::Close);
        auto* select = buttons.addButton(tr("Select"), QDialogButtonBox::ActionRole);
        auto* copy = buttons.addButton(tr("Copy"), QDialogButtonBox::ActionRole);
        auto* apply = buttons.addButton(tr("Replace"), QDialogButtonBox::ActionRole);
        auto* paste = buttons.addButton(tr("Paste"), QDialogButtonBox::ActionRole);
        layout.addRow(&buttons);
        const auto rectangle = [&] {
            return Rectangle{std::min(firstLine.value(), lastLine.value()),
                             std::max(firstLine.value(), lastLine.value()),
                             std::min(left.value(), right.value()), std::max(left.value(), right.value())};
        };
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(select, &QPushButton::clicked, &dialog, [&] { Current().SelectRectangle(rectangle()); });
        connect(copy, &QPushButton::clicked, &dialog, [&] {
            QApplication::clipboard()->setText(Current().SelectRectangle(rectangle()));
        });
        connect(apply, &QPushButton::clicked, &dialog, [&] {
            if (Current().EditRectangle(rectangle(), {replacement.text()}))
                dialog.accept();
        });
        connect(paste, &QPushButton::clicked, &dialog, [&] {
            auto text = QApplication::clipboard()->text();
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
            if (Current().EditRectangle(rectangle(), text.split(u'\n')))
                dialog.accept();
            else
                result.setText(tr("Clipboard rows must match the rectangle, or contain one row."));
        });
        dialog.exec();
        Current().setExtraSelections({});
    }

    bool RectangleSmokeTest()
    {
        Editor view;
        view.setFont(QFont(QStringLiteral("Menlo"), 12));
        view.insertPlainText(QStringLiteral("abc\nxy\nz"));
        const Rectangle range{1, 3, 2, 3};
        if (view.SelectRectangle(range) != QStringLiteral("b\ny\n") ||
            !view.EditRectangle(range, {QStringLiteral("!")}) ||
            view.toPlainText() != QStringLiteral("a!c\nx!\nz!"))
            return FailFileTest("rectangle", {});
        view.UndoEdit();
        if (view.toPlainText() != QStringLiteral("abc\nxy\nz") ||
            !view.EditRectangle({3, 3, 4, 4}, {QStringLiteral("!")}) ||
            view.toPlainText() != QStringLiteral("abc\nxy\nz  !"))
            return FailFileTest("rectangle undo and virtual space", {});
        view.UndoEdit();
        if (!view.EditRectangle({2, 2, 2, 3}, {QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3")}, true) ||
            view.toPlainText() != QStringLiteral("abc\nx1\nz2\n 3"))
            return FailFileTest("rectangle paste extends through end of document", {});
        Editor mixed;
        mixed.SetEditorMetrics(12, 4);
        mixed.SetGeneratedText(QStringLiteral("A\t桜ｶ🌸e\u0301"));
        if (mixed.SelectRectangle({1, 1, 2, 5}) != QStringLiteral("\t") ||
            mixed.SelectRectangle({1, 1, 5, 7}) != QStringLiteral("桜") ||
            mixed.SelectRectangle({1, 1, 7, 8}) != QStringLiteral("ｶ") ||
            mixed.SelectRectangle({1, 1, 8, 10}) != QStringLiteral("🌸") ||
            mixed.SelectRectangle({1, 1, 10, 11}) != QStringLiteral("e\u0301"))
            return FailFileTest("rectangle columns and complete character boundaries", {});
        QTextDocument python;
        python.setPlainText(QStringLiteral("def example():\\n    return 42"));
        ExtensionHighlighter pythonSyntax(&python, QStringLiteral("example.py"));
        pythonSyntax.rehighlight();
        if (python.firstBlock().layout()->formats().isEmpty())
            return FailFileTest("Python extension highlight", {});
        Editor source;
        source.insertPlainText(QStringLiteral("int value = 1; // comment"));
        source.SetHighlight(true);
        QApplication::processEvents();
        SyntaxColors colors;
        colors[Keyword] = QColor("#a12345");
        colors[Number] = QColor("#123abc");
        source.SetSyntaxColors(colors);
        const auto formats = source.document()->firstBlock().layout()->formats();
        if (formats.size() != 3 || formats[0].format.foreground().color() != colors[Keyword] ||
            formats[1].format.foreground().color() != colors[Number] || source.toPlainText() !=
            QStringLiteral("int value = 1; // comment"))
            return FailFileTest("custom syntax highlighting", {});
        return true;
    }

    bool SearchSmokeTest()
    {
        const auto* bar = findChild<QToolBar*>(QStringLiteral("editorToolBar"));
        const auto actions = bar->actions();
        const auto find = std::find_if(commands_.cbegin(), commands_.cend(), [](const Command& command) {
            return command.id == QStringLiteral("find");
        });
        const auto findIndex = actions.indexOf(find->action);
        if (findIndex < 0 || findIndex + 2 >= actions.size() ||
            actions.at(findIndex + 1)->icon().isNull() || actions.at(findIndex + 2)->icon().isNull())
            return FailFileTest("search navigation icons on the toolbar", {});
        NewTab();
        auto& active = Current();
        active.SetGeneratedText(QStringLiteral("one\n二\none"));
        active.GoToLine(2);
        if (active.CurrentLine() != 2 || active.CurrentColumn() != 1 ||
            !positionStatus_->text().contains(QStringLiteral("2")))
            return FailFileTest("logical line jump and status bar", QStringLiteral("%1:%2 %3").arg(active.CurrentLine()).arg(active.CurrentColumn()).arg(positionStatus_->text()));
        lastSearch_ = QStringLiteral("one");
        actions.at(findIndex + 1)->trigger();
        if (active.CurrentLine() != 3)
            return FailFileTest("repeat search forward", {});
        actions.at(findIndex + 2)->trigger();
        if (active.CurrentLine() != 1)
            return FailFileTest("repeat search backward", {});
        CloseTab(tabs_->currentIndex());
        Editor view;
        view.insertPlainText(QStringLiteral("桜 abc\nABC 桜"));
        view.moveCursor(QTextCursor::Start);
        if (!view.Find(QStringLiteral("abc"), false, Qt::CaseInsensitive) ||
            view.textCursor().selectedText() != QStringLiteral("abc") ||
            !view.Find(QStringLiteral("abc"), true, Qt::CaseInsensitive) ||
            view.textCursor().selectedText() != QStringLiteral("ABC") ||
            !view.ReplaceMatch(QStringLiteral("ABC"), QStringLiteral("木"), Qt::CaseSensitive) ||
            view.ReplaceAll(QStringLiteral("桜"), QStringLiteral("春"), Qt::CaseSensitive) != 2 ||
            view.toPlainText() != QStringLiteral("春 abc\n木 春"))
            return FailFileTest("search or replace", {});
        view.UndoEdit();
        if (view.toPlainText() != QStringLiteral("桜 abc\n木 桜"))
            return FailFileTest("undo replace all", {});
        view.SetGeneratedText(QStringLiteral("項目 123\n項目 456"));
        view.MarkSearchStart();
        const auto expression = CompileSearchExpression(QStringLiteral(R"(^項目 (\d+)$)"), Qt::CaseSensitive);
        if (!view.FindRegex(expression, false, false) || !view.FindRegex(expression, false, false) ||
            view.CurrentLine() != 2 || view.FindRegex(expression, false, false) ||
            !view.FindRegex(expression, false, true) || view.CurrentLine() != 1)
            return FailFileTest("regex find and wrap options", {});
        if (!view.ReplaceRegexMatch(expression, QStringLiteral("[$1]"), false) ||
            view.toPlainText() != QStringLiteral("[123]\n項目 456"))
            return FailFileTest("regex replacement capture", {});
        view.UndoEdit();
        if (view.ReplaceRegexAll(expression, QStringLiteral("[$1]")) != 2 ||
            view.toPlainText() != QStringLiteral("[123]\n[456]"))
            return FailFileTest("regex replace all captures", {});
        view.UndoEdit();
        if (view.toPlainText() != QStringLiteral("項目 123\n項目 456"))
            return FailFileTest("undo regex replace all", {});

        view.SetGeneratedText(QStringLiteral("a\nb"));
        view.MarkSearchStart();
        const auto starts = CompileSearchExpression(QStringLiteral("^"), Qt::CaseSensitive);
        if (!view.FindRegex(starts, false, false) || view.CurrentLine() != 1 ||
            !view.FindRegex(starts, false, false) || view.CurrentLine() != 2 ||
            view.FindRegex(starts, false, false) || !view.FindRegex(starts, true, false) ||
            view.CurrentLine() != 1 || view.ReplaceRegexAll(starts, QStringLiteral(">")) != 2 ||
            view.toPlainText() != QStringLiteral(">a\n>b"))
            return FailFileTest("zero-width regex navigation and replacement", {});
        view.GoToLine(2);
        view.ReturnToSearchStart();
        if (view.CurrentLine() != 1 || view.FindRegex(QRegularExpression(QStringLiteral("[")), false, true))
            return FailFileTest("return to start and reject invalid regex", {});
        return true;
    }

    void BuildToolBar(QAction* visible)
    {
        auto* bar = new QToolBar(this);
        bar->setObjectName(QStringLiteral("editorToolBar"));
        bar->setMovable(false);
        bar->setFloatable(false);
        bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
        bar->setIconSize(QSize(16, 16));
        addToolBar(Qt::TopToolBarArea, bar);
        for (const auto id : {"new", "open", "save", "", "cut", "copy", "paste", "",
                              "undo", "redo", "", "find", "findNext", "findPrevious", "replace", "grep"}) {
            if (!*id) {
                bar->addSeparator();
                continue;
            }
            const auto action = std::find_if(commands_.cbegin(), commands_.cend(), [id](const Command& command) {
                return command.id == QString::fromLatin1(id);
            });
            if (action != commands_.cend()) {
                static const QHash<QString, QStyle::StandardPixmap> icons{
                    {"new", QStyle::SP_FileIcon}, {"open", QStyle::SP_DirOpenIcon},
                    {"save", QStyle::SP_DialogSaveButton}, {"cut", QStyle::SP_TrashIcon},
                    {"copy", QStyle::SP_FileDialogDetailedView}, {"paste", QStyle::SP_DialogApplyButton},
                    {"undo", QStyle::SP_ArrowBack}, {"redo", QStyle::SP_ArrowForward},
                    {"find", QStyle::SP_FileDialogContentsView}, {"findNext", QStyle::SP_ArrowDown},
                    {"findPrevious", QStyle::SP_ArrowUp}, {"replace", QStyle::SP_BrowserReload},
                    {"grep", QStyle::SP_DirIcon}
                };
                action->action->setIcon(style()->standardIcon(icons.value(QString::fromLatin1(id), QStyle::SP_FileIcon)));
                bar->addAction(action->action);
            }
        }
        searchBox_ = new QLineEdit(bar);
        searchBox_->setClearButtonEnabled(true);
        searchBox_->setMaximumWidth(220);
        bar->addWidget(searchBox_);
        connect(searchBox_, &QLineEdit::returnPressed, this, [this] {
            if (searchBox_->text().isEmpty())
                return;
            lastSearch_ = searchBox_->text();
            Current().MarkSearchStart();
            RepeatSearch(false);
            Current().setFocus();
        });
        bar->setVisible(visible->isChecked());
        connect(visible, &QAction::toggled, this, [this, bar](bool show) {
            settings_.setValue("view/toolbar", show);
            bar->setVisible(show);
        });
    }

    void UpdateDocumentStatus()
    {
        if (!positionStatus_ || !tabs_->currentWidget())
            return;
        auto& view = Current();
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto encoding = EncodingLabel(view.FileEncoding());
        positionStatus_->setText((japanese ? QStringLiteral("%1行 %2桁    %3    %4")
                                            : QStringLiteral("Line %1, Col %2    %3    %4"))
            .arg(view.CurrentLine()).arg(view.CurrentColumn()).arg(encoding, view.LineEnding()));
    }

    void ShowGoToLine()
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        bool accepted = false;
        const auto line = QInputDialog::getInt(this,
            japanese ? QStringLiteral("指定行へジャンプ") : QStringLiteral("Go to Line"),
            japanese ? QStringLiteral("論理行番号") : QStringLiteral("Logical line number"),
            Current().CurrentLine(), 1, Current().LineCount(), 1, &accepted);
        if (accepted)
            Current().GoToLine(line);
    }

    void RepeatSearch(bool backwards)
    {
        if (lastSearch_.isEmpty()) {
            ShowSearch(false);
            return;
        }
        const auto found = searchRegex_
            ? Current().FindRegex(CompileSearchExpression(lastSearch_, searchCase_), backwards, searchWrap_)
            : Current().Find(lastSearch_, backwards, searchCase_, searchWrap_);
        if (!found) {
            const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
            statusBar()->showMessage(japanese ? QStringLiteral("見つかりませんでした") : QStringLiteral("No match"), 2800);
        }
    }

    void ShowSearch(bool replaceMode)
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto label = [japanese](const char* en, const char* ja) {
            return QString::fromUtf8(japanese ? ja : en);
        };
        QDialog dialog(this);
        dialog.setWindowTitle(replaceMode ? label("Replace", "置換") : label("Find", "検索"));
        QFormLayout layout(&dialog);
        QLineEdit query(lastSearch_);
        query.selectAll();
        QLineEdit replacement;
        QCheckBox matchCase(label("Match case", "大文字・小文字を区別する"));
        matchCase.setChecked(searchCase_ == Qt::CaseSensitive);
        QCheckBox regex(label("Regular expression", "正規表現"));
        regex.setChecked(searchRegex_);
        QCheckBox wrap(label("Wrap at start or end", "先頭（末尾）から再検索"));
        wrap.setChecked(searchWrap_);
        QLabel result;
        bool startMarked = false;
        layout.addRow(label("Search text", "検索文字列"), &query);
        if (replaceMode)
            layout.addRow(label("Replace with", "置換後の文字列"), &replacement);
        layout.addRow(&matchCase);
        layout.addRow(&regex);
        layout.addRow(&wrap);
        layout.addRow(&result);
        auto* buttons = new QHBoxLayout;
        layout.addRow(buttons);
        const auto updateSearch = [&] {
            if (query.text().isEmpty()) {
                result.setText(label("Enter a search term", "検索文字列を入力してください"));
                return false;
            }
            const auto sensitivity = matchCase.isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
            if (regex.isChecked()) {
                const auto expression = CompileSearchExpression(query.text(), sensitivity);
                if (!expression.isValid()) {
                    result.setText(label("Invalid regular expression: ", "正規表現に誤りがあります: ") +
                                   expression.errorString());
                    return false;
                }
            }
            if (!startMarked) {
                Current().MarkSearchStart();
                startMarked = true;
            }
            lastSearch_ = query.text();
            searchCase_ = sensitivity;
            searchRegex_ = regex.isChecked();
            searchWrap_ = wrap.isChecked();
            searchBox_->setText(lastSearch_);
            return true;
        };
        auto* previous = new QPushButton(label("Find Previous", "前を検索"), &dialog);
        auto* next = new QPushButton(label("Find Next", "次を検索"), &dialog);
        buttons->addWidget(previous);
        buttons->addWidget(next);
        next->setDefault(true);
        const auto find = [&](bool backwards) {
            if (!updateSearch())
                return;
            const bool found = searchRegex_
                ? Current().FindRegex(CompileSearchExpression(lastSearch_, searchCase_), backwards, searchWrap_)
                : Current().Find(lastSearch_, backwards, searchCase_, searchWrap_);
            result.setText(found ? label("Match found", "見つかりました") : label("No match", "見つかりませんでした"));
            if (found && !replaceMode)
                dialog.accept();
        };
        connect(previous, &QPushButton::clicked, &dialog, [&] { find(true); });
        connect(next, &QPushButton::clicked, &dialog, [&] { find(false); });
        if (replaceMode) {
            auto* replace = new QPushButton(label("Replace", "置換"), &dialog);
            auto* replaceAll = new QPushButton(label("Replace All", "すべて置換"), &dialog);
            buttons->addWidget(replace);
            buttons->addWidget(replaceAll);
            connect(replace, &QPushButton::clicked, &dialog, [&] {
                if (!updateSearch())
                    return;
                const bool replaced = searchRegex_
                    ? Current().ReplaceRegexMatch(CompileSearchExpression(lastSearch_, searchCase_),
                                                  replacement.text(), searchWrap_)
                    : Current().ReplaceMatch(lastSearch_, replacement.text(), searchCase_, searchWrap_);
                result.setText(replaced ? label("Replaced one match", "1件を置換しました")
                                        : label("No match", "見つかりませんでした"));
            });
            connect(replaceAll, &QPushButton::clicked, &dialog, [&] {
                if (!updateSearch())
                    return;
                const auto count = searchRegex_
                    ? Current().ReplaceRegexAll(CompileSearchExpression(lastSearch_, searchCase_), replacement.text())
                    : Current().ReplaceAll(lastSearch_, replacement.text(), searchCase_);
                result.setText(label("Replaced %1 matches", "%1件を置換しました").arg(count));
            });
        }
        auto* close = new QPushButton(label("Close", "閉じる"), &dialog);
        buttons->addWidget(close);
        connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
        dialog.exec();
    }

    struct GrepResult {
        QString text;
        QList<GrepHit> hits;
        qsizetype skipped = 0;
        bool canceled = false;
    };

    static GrepResult RunGrep(const QString& folder, const QString& term, bool recursive,
                              const std::function<bool()>& canceled = {},
                              const QRegularExpression* expression = nullptr,
                              Qt::CaseSensitivity sensitivity = Qt::CaseSensitive)
    {
        GrepResult result;
        QDirIterator files(folder, QDir::Files | QDir::NoSymLinks,
                           recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (files.hasNext()) {
            if (canceled && canceled()) {
                result.canceled = true;
                break;
            }
            const auto path = files.next();
            Encoding encoding = Encoding::Utf8;
            if (const auto text = ReadGrepText(path, &encoding))
                result.text += GrepLines(*text, path, term, &result.hits, encoding, expression, sensitivity);
            else
                ++result.skipped;
        }
        return result;
    }

    void AddGrepResultTab(const QString& folder, const QString& term, GrepResult result)
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto status = result.canceled
            ? (japanese ? QStringLiteral("中止しました。途中結果です。スキップ: %1 件")
                        : QStringLiteral("Canceled. Partial results. Skipped files: %1"))
            : (japanese ? QStringLiteral("検索完了。スキップ: %1 件")
                        : QStringLiteral("Search finished. Skipped files: %1"));
        const auto header = QStringLiteral("Grep: %1\n%2\n%3\n\n").arg(GrepDisplayLine(term), GrepDisplayLine(folder), status.arg(result.skipped));
        auto* view = new Editor;
        view->SetGeneratedText(header + (result.text.isEmpty()
            ? (japanese ? QStringLiteral("一致なし\n") : QStringLiteral("No match\n"))
            : result.text));
        view->SetGrepNavigation([this, hits = std::move(result.hits)](int line) {
            const auto index = line - 5;
            if (index < 0 || index >= hits.size())
                return false;
            const auto& hit = hits.at(index);
            if (OpenFile(hit.path, hit.encoding, false))
                Current().GoToLine(hit.line);
            return true;
        });
        AddTab(view, QStringLiteral("Grep: %1").arg(term));
    }

    void ShowGrep()
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        const auto label = [japanese](const char* en, const char* ja) {
            return QString::fromUtf8(japanese ? ja : en);
        };
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("Grep"));
        QFormLayout layout(&dialog);
        QLineEdit term;
        QLineEdit folder(settings_.value("grep/folder", QDir::homePath()).toString());
        QPushButton browse(label("Browse…", "選択…"));
        auto* folderRow = new QHBoxLayout;
        folderRow->addWidget(&folder, 1);
        folderRow->addWidget(&browse);
        QCheckBox recursive(label("Include subfolders", "サブフォルダを含める"));
        recursive.setChecked(settings_.value("grep/recursive", true).toBool());
        QCheckBox regex(label("Regular expression", "正規表現"));
        QCheckBox matchCase(label("Match case", "大文字・小文字を区別する"));
        regex.setChecked(settings_.value("grep/regex", false).toBool());
        matchCase.setChecked(settings_.value("grep/matchCase", true).toBool());
        QLabel error;
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        auto* start = buttons.button(QDialogButtonBox::Ok);
        start->setText(label("Search", "検索"));
        buttons.button(QDialogButtonBox::Cancel)->setText(label("Cancel", "キャンセル"));
        layout.addRow(label("Search text", "検索文字列"), &term);
        layout.addRow(label("Start folder", "開始フォルダ"), folderRow);
        layout.addRow(&recursive);
        layout.addRow(&regex);
        layout.addRow(&matchCase);
        layout.addRow(&error);
        layout.addRow(&buttons);
        const auto update = [&] {
            start->setEnabled(!term.text().isEmpty() && QFileInfo(folder.text()).isDir());
        };
        connect(&term, &QLineEdit::textChanged, &dialog, update);
        connect(&folder, &QLineEdit::textChanged, &dialog, update);
        connect(&browse, &QPushButton::clicked, &dialog, [&] {
            const auto selected = QFileDialog::getExistingDirectory(&dialog,
                label("Choose Grep Start Folder", "Grepの開始フォルダを選択"), folder.text());
            if (!selected.isEmpty())
                folder.setText(selected);
        });
        const auto sensitivity = [&] { return matchCase.isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive; };
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
            const auto expression = CompileSearchExpression(term.text(), sensitivity());
            if (regex.isChecked() && !expression.isValid()) {
                error.setText(label("Invalid regular expression: ", "正規表現に誤りがあります: ") +
                              expression.errorString());
                return;
            }
            dialog.accept();
        });
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        update();
        term.setFocus();
        if (dialog.exec() != QDialog::Accepted)
            return;

        const auto root = QFileInfo(folder.text()).absoluteFilePath();
        settings_.setValue("grep/folder", root);
        settings_.setValue("grep/recursive", recursive.isChecked());
        settings_.setValue("grep/regex", regex.isChecked());
        settings_.setValue("grep/matchCase", matchCase.isChecked());
        const auto expression = CompileSearchExpression(term.text(), sensitivity());
        GrepResult result;
        {
            QProgressDialog progress(label("Searching files…", "ファイルを検索中…"),
                                     label("Cancel", "中止"), 0, 0, this);
            progress.setWindowModality(Qt::WindowModal);
            progress.show();
            result = RunGrep(root, term.text(), recursive.isChecked(), [&] {
                QApplication::processEvents();
                return progress.wasCanceled();
            }, regex.isChecked() ? &expression : nullptr, sensitivity());
        }
        AddGrepResultTab(root, term.text(), std::move(result));
    }

    bool MacroSmokeTest()
    {
        NewTab();
        auto& source = Current();
        source.SetGeneratedText(QStringLiteral("桜"));
        beginMacroAction_->trigger();
        source.insertPlainText(QStringLiteral("["));
        source.moveCursor(QTextCursor::End);
        source.insertPlainText(QStringLiteral("]"));
        stopMacroAction_->trigger();
        if (source.toPlainText() != QStringLiteral("[桜]") || !playMacroAction_->isEnabled())
            return FailFileTest("record edits with cursor movement", {});
        source.UndoEdit();
        source.UndoEdit();
        CloseTab(tabs_->currentIndex());

        NewTab();
        auto& target = Current();
        target.SetGeneratedText(QStringLiteral("前木後"));
        auto cursor = target.textCursor();
        cursor.setPosition(1);
        target.setTextCursor(cursor);
        playMacroAction_->trigger();
        if (target.toPlainText() != QStringLiteral("前[木]後") || target.textCursor().position() != 4)
            return FailFileTest("replay macro at a new position", {});
        target.UndoEdit();
        if (target.toPlainText() != QStringLiteral("前木後") || target.Modified())
            return FailFileTest("one Undo restores the target", {});
        target.SetGeneratedText(QStringLiteral("🌸"));
        if (target.PlayMacro(macro_) || target.Modified() || target.toPlainText() != QStringLiteral("🌸"))
            return FailFileTest("invalid macro replay makes no edits", {});
        CloseTab(tabs_->currentIndex());
        return true;
    }

    bool GrepFolderSmokeTest()
    {
        QTemporaryDir dir;
        if (!dir.isValid() || !QDir(dir.path()).mkdir("nested"))
            return FailFileTest("Grep folder fixture", {});
        for (const auto& name : {QStringLiteral("top.txt"), QStringLiteral("nested/deep.txt")}) {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::WriteOnly) || file.write("target\n") != 7)
                return FailFileTest("Grep file fixture", file.errorString());
        }
        const auto shallow = RunGrep(dir.path(), QStringLiteral("target"), false);
        const auto deep = RunGrep(dir.path(), QStringLiteral("target"), true);
        if (!shallow.text.contains("top.txt:1: target") || shallow.text.contains("deep.txt") ||
            !deep.text.contains("top.txt:1: target") || !deep.text.contains("deep.txt:1: target"))
            return FailFileTest("Grep recursively only when requested", {});
        const auto regex = CompileSearchExpression(QStringLiteral("^T.RGET$"), Qt::CaseInsensitive);
        const auto regexResult = RunGrep(dir.path(), regex.pattern(), true, {}, &regex);
        if (regexResult.hits.size() != 2)
            return FailFileTest("Grep regex and case-insensitive match", {});
        const auto before = tabs_->count();
        AddGrepResultTab(dir.path(), QStringLiteral("target"), deep);
        if (tabs_->count() != before + 1 || !Current().toPlainText().contains("deep.txt:1: target") ||
            Current().Modified() || !tabs_->tabText(tabs_->currentIndex()).startsWith("Grep:"))
            return FailFileTest("Grep creates a new result tab", {});
        auto& resultTab = Current();
        const auto deepHit = std::find_if(deep.hits.cbegin(), deep.hits.cend(), [](const GrepHit& hit) {
            return hit.path.endsWith(QStringLiteral("deep.txt"));
        });
        if (deepHit == deep.hits.cend() || !resultTab.ActivateGrepLine(5 + (deepHit - deep.hits.cbegin())) ||
            !Current().Path().endsWith(QStringLiteral("deep.txt")) || Current().CurrentLine() != 1)
            return FailFileTest("Grep result opens the source at its line", {});
        CloseTab(tabs_->currentIndex());
        tabs_->setCurrentWidget(&resultTab);
        CloseTab(tabs_->currentIndex());
        return true;
    }

    bool EncodingSmokeTest()
    {
        const QTemporaryDir directory;
        const auto path = directory.filePath("cp932.txt");
        const QByteArray cp932("\x81\x60\x87\x40\xfa\x40\r\n", 8);
        QFile fixture(path);
        if (!directory.isValid() || !fixture.open(QIODevice::WriteOnly) ||
            fixture.write(cp932) != cp932.size())
            return false;
        fixture.close();

        const auto grepText = ReadGrepText(path);
        if (!grepText || !GrepLines(*grepText, path, QStringLiteral("①"))
                             .endsWith(QStringLiteral(":1: ～①ⅰ\n")) ||
            GrepLines(u"a\r\n桜\r桜", QStringLiteral("f"), QStringLiteral("桜")) !=
                QStringLiteral("f:2: 桜\nf:3: 桜\n"))
            return FailFileTest("mixed-encoding grep and line numbering", {});
        Editor view;
        QString error;
        if (view.Load(path, error) || !view.Load(path, error, Encoding::Cp932) ||
            view.toPlainText() != QStringLiteral("～①ⅰ\n") || !view.Save(path, error))
            return FailFileTest("CP932 load and unchanged save", error);
        view.moveCursor(QTextCursor::End);
        view.insertPlainText(QStringLiteral("桜"));
        if (!view.Save(path, error))
            return FailFileTest("CP932 Japanese edit", error);
        QFile saved(path);
        if (!saved.open(QIODevice::ReadOnly) || !saved.readAll().endsWith("\r\n\x8d\xf7"))
            return FailFileTest("CP932 saved bytes", saved.errorString());
        saved.close();
        view.insertPlainText(QStringLiteral("🌸"));
        const auto rejected = directory.filePath("unrepresentable.txt");
        if (view.Save(rejected, error) || QFileInfo::exists(rejected) || !view.Modified() ||
            !view.Save(directory.filePath("utf8.txt"), error, Encoding::Utf8))
            return FailFileTest("CP932 lossless validation and UTF-8 save", error);
        if (view.ChangeEncoding(Encoding::Cp932, error) || view.FileEncoding() != Encoding::Utf8)
            return FailFileTest("unrepresentable text prevents changing the save encoding", error);

        Editor converted;
        if (!converted.Load(path, error, Encoding::Cp932))
            return FailFileTest("load for changing save encoding", error);
        converted.moveCursor(QTextCursor::End);
        converted.insertPlainText(QStringLiteral("春"));
        const auto before = converted.textCursor().position();
        const auto edited = converted.toPlainText();
        if (!converted.ChangeEncoding(Encoding::Utf8, error) || converted.toPlainText() != edited ||
            converted.textCursor().position() != before || !converted.Modified() ||
            converted.DiskEncoding() != Encoding::Cp932)
            return FailFileTest("change save encoding keeps text, cursor and disk encoding", error);
        QFile original(path);
        if (!original.open(QIODevice::ReadOnly) || !original.readAll().endsWith("\x8d\xf7"))
            return FailFileTest("encoding selection does not write the file", original.errorString());
        original.close();
        converted.UndoEdit();
        if (!converted.Modified() || !converted.ChangeEncoding(Encoding::Cp932, error) || converted.Modified())
            return FailFileTest("encoding-only changes and reverting to original encoding", error);
        converted.RedoEdit();
        if (!converted.ChangeEncoding(Encoding::Utf8, error) || !converted.Save(path, error) ||
            converted.Modified() || converted.DiskEncoding() != Encoding::Utf8)
            return FailFileTest("save encoding conversion", error);
        Editor reopened;
        if (!reopened.Load(path, error) || reopened.toPlainText() != edited)
            return FailFileTest("reopen converted UTF-8", error);

        const auto unencodable = QStringLiteral("①🌸あ☃\n");
        const auto replaced = QStringLiteral("①??あ??\n");
        const auto cancel = [] { return false; };
        const auto approve = [] { return true; };
        Editor lossy;
        lossy.SetGeneratedText(unencodable);
        if (lossy.ChangeEncoding(Encoding::Cp932, error, cancel) || !error.isEmpty() ||
            lossy.FileEncoding() != Encoding::Utf8 || lossy.toPlainText() != unencodable)
            return FailFileTest("cancelling replacement leaves text and encoding intact", error);
        if (!lossy.ChangeEncoding(Encoding::Cp932, error, approve) ||
            lossy.FileEncoding() != Encoding::Cp932 || lossy.toPlainText() != replaced)
            return FailFileTest("changing encoding replaces only unrepresentable characters", error);
        lossy.UndoEdit();
        if (lossy.toPlainText() != unencodable)
            return FailFileTest("undo restores original characters", error);

        const auto lossyPath = directory.filePath("replaced.txt");
        if (lossy.Save(lossyPath, error, Encoding::Cp932, cancel) || QFileInfo::exists(lossyPath) ||
            lossy.Save(directory.path(), error, Encoding::Cp932, approve) || lossy.toPlainText() != unencodable)
            return FailFileTest("cancelled and failed saves preserve the text", error);
        if (!lossy.Save(lossyPath, error, Encoding::Cp932, approve) || lossy.Modified() ||
            lossy.toPlainText() != replaced || !reopened.Load(lossyPath, error, Encoding::Cp932) ||
            reopened.toPlainText() != replaced)
            return FailFileTest("approved save writes replacement text and updates the editor", error);

        bool encodingPickerFound = false;
        QString selectedPath;
        const auto saveAsPath = directory.filePath("save-as.txt");
        const auto lineEndingSource = directory.filePath("crlf.txt");
        QFile crlfFile(lineEndingSource);
        if (!crlfFile.open(QIODevice::WriteOnly) || crlfFile.write("one\r\ntwo\r\n") != 10)
            return FailFileTest("CRLF fixture for Save As", crlfFile.errorString());
        crlfFile.close();
        Editor saveAsSource;
        if (!saveAsSource.Load(lineEndingSource, error))
            return FailFileTest("load CRLF fixture for Save As", error);
        QTimer chooseEncoding;
        connect(&chooseEncoding, &QTimer::timeout, this, [&] {
            auto* dialog = findChild<QFileDialog*>();
            if (!dialog || !dialog->isVisible())
                return;
            chooseEncoding.stop();
            auto* formats = dialog->findChild<QComboBox*>(QStringLiteral("saveEncoding"));
            auto* lineEndings = dialog->findChild<QComboBox*>(QStringLiteral("saveLineEnding"));
            auto* fileName = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"));
            if (!formats || !fileName || formats->currentIndex() != 0 || formats->count() != 2 ||
                !lineEndings || lineEndings->count() != 3 || lineEndings->currentText() != QStringLiteral("CRLF")) {
                dialog->reject();
                return;
            }
            encodingPickerFound = true;
            formats->setCurrentIndex(1);
            lineEndings->setCurrentText(QStringLiteral("CR"));
            dialog->setDirectory(directory.path());
            fileName->setFocus();
            fileName->selectAll();
            QInputMethodEvent input;
            input.setCommitString(QFileInfo(saveAsPath).fileName());
            QApplication::sendEvent(fileName, &input);
            QTimer::singleShot(0, dialog, [dialog, &selectedPath] {
                selectedPath = dialog->selectedFiles().value(0);
                static_cast<QDialog*>(dialog)->accept();
            });
        });
        QTimer dialogTimeout;
        connect(&dialogTimeout, &QTimer::timeout, this, [] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        dialogTimeout.start(3000);
        chooseEncoding.start(30);
        if (!Save(saveAsSource, true) || !encodingPickerFound || QFileInfo(saveAsSource.Path()) != QFileInfo(saveAsPath) ||
            saveAsSource.DiskEncoding() != Encoding::Cp932 || saveAsSource.LineEnding() != QStringLiteral("CR") ||
            saveAsSource.toPlainText() != QStringLiteral("one\ntwo\n"))
            return FailFileTest("Save As defaults to CRLF and switches to CR",
                                QStringLiteral("picker=%1 selected=%2 saved=%3")
                                    .arg(encodingPickerFound).arg(selectedPath, saveAsSource.Path()));
        QFile savedAs(saveAsPath);
        if (!savedAs.open(QIODevice::ReadOnly) || savedAs.readAll() != "one\rtwo\r")
            return FailFileTest("Save As writes CR bytes", savedAs.errorString());
        savedAs.close();
        saveAsSource.moveCursor(QTextCursor::End);
        saveAsSource.insertPlainText(QStringLiteral("three\n"));
        if (!saveAsSource.Save(saveAsPath, error) || !savedAs.open(QIODevice::ReadOnly) ||
            savedAs.readAll() != "one\rtwo\rthree\r")
            return FailFileTest("subsequent save keeps the chosen line ending", error);
        const auto lfPath = directory.filePath("lf.txt");
        if (!saveAsSource.Save(lfPath, error, {}, {}, QByteArray("\n")))
            return FailFileTest("changing only the line ending saves an unmodified document", error);
        QFile lfFile(lfPath);
        return (lfFile.open(QIODevice::ReadOnly) && lfFile.readAll() == "one\ntwo\nthree\n") ||
            FailFileTest("Save As writes LF bytes instead of reusing the original CR bytes", lfFile.errorString());
    }

    bool FailFileTest(const char* step, const QString& error)
    {
        qWarning() << "File smoke test failed at" << step << error;
        return false;
    }

    bool FileSmokeTest()
    {
        QString error;
        const QTemporaryDir temporary;
        if (!temporary.isValid())
            return FailFileTest("temporary directory", error);
        const auto path = temporary.filePath("桜.txt");
        const auto copy = temporary.filePath("copy.txt");
        const QByteArray original = QByteArray("\xef\xbb\xbf") + QStringLiteral("桜\r\n🌸").toUtf8();
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
        };
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        Editor view;
        if (!write(path, original) || !view.Load(path, error) || view.Modified() ||
            view.toPlainText() != QStringLiteral("桜\n🌸"))
            return FailFileTest("UTF-8 BOM and CRLF load", error);
        view.moveCursor(QTextCursor::End);
        view.insertPlainText(QStringLiteral("\nend"));
        if (!view.Modified() || !view.Save(path, error) || view.Modified() ||
            read(path) != original + "\r\nend")
            return FailFileTest("CRLF save", error);
        view.UndoEdit();
        if (!view.Modified())
            return FailFileTest("undo modified flag", error);
        view.RedoEdit();
        if (view.Modified())
            return FailFileTest("redo saved flag", error);
        view.moveCursor(QTextCursor::End);
        view.insertPlainText(QStringLiteral("!"));

        if (view.Save(temporary.path(), error) || !view.Modified() || view.Path() != path ||
            read(path) != original + "\r\nend")
            return FailFileTest("failed save", error);
        if (!write(path, "external") || view.Save(path, error) || !view.Modified() ||
            read(path) != "external" || !view.Save(copy, error) || view.Modified() ||
            view.Path() != copy || !read(copy).contains("\r\nend!"))
            return FailFileTest("external change and Save As", error);

        const auto invalid = temporary.filePath("invalid.txt");
        if (!write(invalid, QByteArray("a\xf0", 2)) || view.Load(invalid, error) ||
            view.Path() != copy)
            return FailFileTest("invalid UTF-8", error);
        if (!write(invalid, "a\r\nb\n") || view.Load(invalid, error))
            return FailFileTest("mixed EOL", error);

        return MeasureFile(temporary.filePath("many-lines.txt"),
                           (QByteArray(79, 'a') + '\n').repeated(131072)) &&
               MeasureFile(temporary.filePath("long-line.txt"), QByteArray(1024 * 1024, 'a'));
    }

    bool MeasureFile(const QString& path, const QByteArray& input)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(input) != input.size() || !file.flush())
            return false;
        file.close();
        Editor view;
        view.resize(900, 620);
        QString error;
        QElapsedTimer timer;
        timer.start();
        if (!view.Load(path, error))
            return false;
        view.show();
        QApplication::processEvents();
        const auto openMs = timer.restart();
        view.insertPlainText(QStringLiteral("x"));
        QApplication::processEvents();
        const auto editMs = timer.restart();
        if (!view.Save(path, error))
            return false;
        const auto saveMs = timer.elapsed();
        qInfo("%lld bytes: open and paint %lld ms, insert and paint %lld ms, save %lld ms",
              static_cast<long long>(input.size()), static_cast<long long>(openMs),
              static_cast<long long>(editMs), static_cast<long long>(saveMs));
        return QFileInfo(path).size() == input.size() + 1;
    }

    MarkdownPreview* ShowMarkdownPreview(Editor& editor)
    {
        auto* preview = static_cast<MarkdownPreview*>(
            editor.findChild<QTextBrowser*>(QStringLiteral("markdownPreview"), Qt::FindDirectChildrenOnly));
        if (!preview)
            preview = new MarkdownPreview(editor);
        preview->setWindowTitle(QStringLiteral("Markdown — %1").arg(tabs_->tabText(tabs_->indexOf(&editor))));
        preview->show();
        preview->raise();
        preview->activateWindow();
        return preview;
    }

    bool MarkdownSmokeTest()
    {
        QTemporaryDir fixture;
        QImage icon(8, 8, QImage::Format_RGB32);
        icon.fill(Qt::magenta);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        QTcpServer server;
        if (!icon.save(&buffer, "PNG") || !server.listen(QHostAddress::LocalHost))
            return FailFileTest("HTTP image fixture", server.errorString());
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto* socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, &png] {
                if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                    return;
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nConnection: close\r\n"
                              "Content-Length: " + QByteArray::number(png.size()) + "\r\n\r\n" + png);
                socket->disconnectFromHost();
            });
        });
        const QUrl remote(QStringLiteral("http://127.0.0.1:%1/icon.png").arg(server.serverPort()));
        const auto path = fixture.filePath(QStringLiteral("preview.md"));
        QFile file(path);
        if (!fixture.isValid() || !icon.save(fixture.filePath(QStringLiteral("test image.png"))) ||
            !file.open(QIODevice::WriteOnly) ||
            file.write("# Preview\n\n| First | Second |\n| --- | --- |\n| A | B |\n\n"
                       "- [x] Task\n\n~~done~~\n\n![Local image](test%20image.png)\n\n![Remote image](" +
                       remote.toEncoded() + ")\n") <= 0)
            return FailFileTest("Markdown fixture", file.errorString());
        file.close();
        if (!OpenFile(path, Encoding::Utf8))
            return FailFileTest("Markdown source file", {});
        auto& editor = Current();
        markdownPreviewAction_->trigger();
        auto* preview = ShowMarkdownPreview(editor);
        const auto* document = preview->document();
        const auto markup = document->toMarkdown();
        const auto image = document->resource(QTextDocument::ImageResource,
                                              QUrl(QStringLiteral("test%20image.png"))).value<QImage>();
        QEventLoop waitForImage;
        QTimer poll;
        QImage remoteImage;
        connect(&poll, &QTimer::timeout, &waitForImage, [&] {
            remoteImage = document->resource(QTextDocument::ImageResource, remote).value<QImage>();
            if (!remoteImage.isNull())
                waitForImage.quit();
        });
        poll.start(20);
        QTimer::singleShot(3000, &waitForImage, &QEventLoop::quit);
        waitForImage.exec();
        const bool rendered = !document->rootFrame()->childFrames().isEmpty() &&
            markup.contains(QStringLiteral("[x] Task")) && markup.contains(QStringLiteral("~~done~~")) &&
            image.size() == icon.size() && image.pixelColor(0, 0) == QColor(Qt::magenta) &&
            remoteImage.size() == icon.size() && remoteImage.pixelColor(0, 0) == QColor(Qt::magenta);
        CloseTab(tabs_->currentIndex());
        return rendered || FailFileTest("GFM table, task list, strikethrough, relative and HTTP images", markup);
    }

    void CloseTab(int index)
    {
        auto* view = static_cast<Editor*>(tabs_->widget(index));
        if (!view || !ConfirmClose(*view))
            return;
        if (view == recordingEditor_)
            StopMacro();
        if (auto* preview = view->findChild<QTextBrowser*>(QStringLiteral("markdownPreview"), Qt::FindDirectChildrenOnly))
            preview->close();
        tabs_->removeTab(index);
        view->deleteLater();
        if (!tabs_->count())
            close();
    }

    void NewTab()
    {
        AddTab(new Editor, tr("Untitled %1").arg(nextTab_++));
    }

    void AddTab(Editor* view, const QString& untitled = {})
    {
        ApplyEditorMetrics(*view);
        view->SetLineNumbers(lineNumbersAction_->isChecked());
        view->SetWrap(wrapAction_->isChecked());
        view->SetRectangleMode(rectangleAction_->isChecked());
        view->SetSyntaxColors(ReadSyntaxColors());
        view->SetHighlight(syntaxAction_->isChecked());
        view->RefreshExtensionHighlight();
        const int index = tabs_->addTab(view, {});
        auto updateTitle = [this, view, untitled] {
            const int tab = tabs_->indexOf(view);
            if (tab < 0)
                return;
            auto title = view->Path().isEmpty() ? untitled : QFileInfo(view->Path()).fileName();
            if (view->Modified())
                title += QLatin1Char('*');
            tabs_->setTabText(tab, title);
            tabs_->setTabIcon(tab, style()->standardIcon(QStyle::SP_FileIcon));
            tabs_->setTabToolTip(tab, view->Path());
        };
        connect(view, &QPlainTextEdit::cursorPositionChanged, this, &Window::UpdateDocumentStatus);
        connect(view->document(), &QTextDocument::modificationChanged, this, updateTitle);
        connect(view, &QWidget::windowTitleChanged, this, updateTitle);
        updateTitle();
        tabs_->setCurrentIndex(index);
        view->setFocus();
    }

    static constexpr int recentLimit_ = 12;

    struct RecentFile {
        QString path;
        Encoding encoding;
    };

    void BuildRecentMenu(QMenu* file)
    {
        if (persistRecent_) {
            for (const auto& item : settings_.value("files/recent").toList()) {
                const auto record = item.toMap();
                const auto path = record.value("path").toString();
                if (!path.isEmpty() && recentFiles_.size() < recentLimit_) {
                    recentFiles_.append({path, record.value("cp932").toBool() ? Encoding::Cp932 : Encoding::Utf8});
                }
            }
        }
        auto* menu = file->addMenu(tr("Recently Opened Files"));
        recentEmpty_ = menu->addAction(QString());
        recentEmpty_->setEnabled(false);
        for (int i = 0; i < recentLimit_; ++i) {
            recentActions_.at(i) = menu->addAction(QString(), this, [this, i] { OpenRecent(i); });
        }
        menu->addSeparator();
        recentClear_ = menu->addAction(QString(), this, [this] {
            recentFiles_.clear();
            SaveRecentFiles();
        });
    }

    void RefreshRecentMenu(bool japanese)
    {
        recentEmpty_->setText(japanese ? QStringLiteral("履歴はありません") : QStringLiteral("No recent files"));
        recentEmpty_->setVisible(recentFiles_.isEmpty());
        recentClear_->setText(japanese ? QStringLiteral("履歴を消去") : QStringLiteral("Clear History"));
        recentClear_->setEnabled(!recentFiles_.isEmpty());
        for (int i = 0; i < recentLimit_; ++i) {
            auto* entry = recentActions_.at(i);
            entry->setVisible(i < recentFiles_.size());
            if (i >= recentFiles_.size())
                continue;
            const auto& recent = recentFiles_.at(i);
            const QFileInfo info(recent.path);
            const auto encoding = EncodingLabel(recent.encoding);
            auto title = QStringLiteral("%1  [%2]  —  %3").arg(info.fileName(), encoding, info.path());
            entry->setText(title.replace(u'&', QStringLiteral("&&")));
            entry->setToolTip(recent.path);
        }
    }

    void SaveRecentFiles()
    {
        if (persistRecent_) {
            QVariantList records;
            for (const auto& item : recentFiles_)
                records.append(QVariantMap{{"path", item.path}, {"cp932", item.encoding == Encoding::Cp932}});
            settings_.setValue("files/recent", records);
        }
        RefreshRecentMenu(settings_.value("view/language", "ja") == QStringLiteral("ja"));
    }

    void RememberRecentFile(const QString& path, Encoding encoding)
    {
        const QFileInfo info(path);
        recentFiles_.removeIf([&](const RecentFile& item) {
            return info.absoluteFilePath() == item.path || info == QFileInfo(item.path);
        });
        recentFiles_.prepend({info.absoluteFilePath(), encoding});
        if (recentFiles_.size() > recentLimit_)
            recentFiles_.removeLast();
        SaveRecentFiles();
    }

    void OpenRecent(int index)
    {
        if (index >= recentFiles_.size())
            return;
        const auto item = recentFiles_.at(index);
        if (!QFileInfo::exists(item.path)) {
            recentFiles_.removeAt(index);
            SaveRecentFiles();
            const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
            QMessageBox::information(this, japanese ? QStringLiteral("ファイルが見つかりません") :
                                                       QStringLiteral("File Not Found"), item.path);
            return;
        }
        OpenFile(item.path, item.encoding);
    }

    bool RecentFilesSmokeTest()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("桜.txt");
        QFile file(path);
        if (!dir.isValid() || !file.open(QIODevice::WriteOnly) ||
            file.write("\x8d\xf7", 2) != 2)
            return FailFileTest("recent CP932 file fixture", file.errorString());
        file.close();
        const auto path2 = dir.filePath("plain.txt");
        QFile plain(path2);
        if (!plain.open(QIODevice::WriteOnly) || plain.write("test") != 4)
            return FailFileTest("recent UTF-8 file fixture", plain.errorString());
        plain.close();
        if (!OpenFile(path) || Current().DiskEncoding() != Encoding::Cp932 ||
            Current().toPlainText() != QStringLiteral("桜") ||
            !OpenFile(path2) || Current().DiskEncoding() != Encoding::Utf8 ||
            !OpenFile(path) || recentFiles_.size() != 2 ||
            recentFiles_.front().path != path || !recentActions_[0]->text().contains(EncodingLabel(Encoding::Cp932)))
            return FailFileTest("recent order, deduplication and encoding", {});
        CloseTab(tabs_->currentIndex());
        recentActions_[0]->trigger();
        if (Current().Path() != path || Current().toPlainText() != QStringLiteral("桜"))
            return FailFileTest("reopening from the recent menu as CP932", {});
        CloseTab(tabs_->currentIndex());
        recentClear_->trigger();
        return recentFiles_.isEmpty() && !recentActions_[0]->isVisible() && recentEmpty_->isVisible();
    }

    void ChooseFile()
    {
        const auto path = QFileDialog::getOpenFileName(this, tr("Open Text File"));
        if (!path.isEmpty())
            OpenFile(path);
    }

    bool OpenFile(const QString& path, std::optional<Encoding> encoding = {}, bool reopenWithEncoding = true)
    {
        for (int i = 0; i < tabs_->count(); ++i) {
            const auto& openPath = static_cast<Editor*>(tabs_->widget(i))->Path();
            if (!openPath.isEmpty() && QFileInfo(openPath) == QFileInfo(path)) {
                tabs_->setCurrentIndex(i);
                auto& current = Current();
                if (reopenWithEncoding && encoding && current.DiskEncoding() != *encoding) {
                    if (&current == recordingEditor_)
                        StopMacro();
                    if (!ConfirmClose(current))
                        return false;
                    QString error;
                    if (!current.Load(path, error, encoding)) {
                        QMessageBox::warning(this, tr("Could Not Reopen File"), error);
                        return false;
                    }
                }
                UpdateEncodingChecks();
                RememberRecentFile(path, current.DiskEncoding());
                return true;
            }
        }
        auto view = std::make_unique<Editor>();
        QString error;
        if (!view->Load(path, error, encoding)) {
            QMessageBox::warning(this, tr("Could Not Open File"), error);
            return false;
        }
        const auto detectedEncoding = view->DiskEncoding();
        AddTab(view.release());
        RememberRecentFile(path, detectedEncoding);
        return true;
    }

    bool Save(Editor& view, bool choosePath = false)
    {
        auto path = view.Path();
        auto encoding = view.FileEncoding();
        QByteArray ending;
        if (choosePath || path.isEmpty()) {
            const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
            QFileDialog dialog(this, japanese ? QStringLiteral("別名で保存") : tr("Save As"));
            dialog.setOption(QFileDialog::DontUseNativeDialog);
            dialog.setAcceptMode(QFileDialog::AcceptSave);
            dialog.setFileMode(QFileDialog::AnyFile);
            if (!path.isEmpty())
                dialog.selectFile(path);
            auto* formats = new QComboBox(&dialog);
            formats->setObjectName(QStringLiteral("saveEncoding"));
            formats->addItem(EncodingLabel(Encoding::Utf8));
            formats->addItem(japanese ? EncodingLabel(Encoding::Cp932) : tr("Extended Shift-JIS"));
            formats->setCurrentIndex(encoding == Encoding::Cp932 ? 1 : 0);
            auto* label = new QLabel(japanese ? QStringLiteral("保存文字コード") : tr("Encoding"), &dialog);
            label->setBuddy(formats);
            auto* grid = qobject_cast<QGridLayout*>(dialog.layout());
            const int row = grid->rowCount();
            grid->addWidget(label, row, 0);
            grid->addWidget(formats, row, 1, 1, grid->columnCount() - 1);
            auto* lineEndings = new QComboBox(&dialog);
            lineEndings->setObjectName(QStringLiteral("saveLineEnding"));
            lineEndings->addItem(QStringLiteral("LF"), QByteArray("\n"));
            lineEndings->addItem(QStringLiteral("CRLF"), QByteArray("\r\n"));
            lineEndings->addItem(QStringLiteral("CR"), QByteArray("\r"));
            lineEndings->setCurrentText(view.LineEnding());
            auto* lineEndingLabel = new QLabel(japanese ? QStringLiteral("改行コード") : tr("Line Endings"), &dialog);
            lineEndingLabel->setBuddy(lineEndings);
            grid->addWidget(lineEndingLabel, row + 1, 0);
            grid->addWidget(lineEndings, row + 1, 1, 1, grid->columnCount() - 1);
            if (dialog.exec() != QDialog::Accepted)
                return false;
            path = dialog.selectedFiles().value(0);
            encoding = formats->currentIndex() == 1 ? Encoding::Cp932 : Encoding::Utf8;
            ending = lineEndings->currentData().toByteArray();
        }
        if (path.isEmpty())
            return false;
        const QFileInfo destination(path);
        for (int i = 0; i < tabs_->count(); ++i) {
            const auto* other = static_cast<Editor*>(tabs_->widget(i));
            if (other == &view || other->Path().isEmpty())
                continue;
            const QFileInfo openFile(other->Path());
            if (openFile.absoluteFilePath() == destination.absoluteFilePath() ||
                (destination.exists() && openFile.exists() && openFile == destination)) {
                QMessageBox::warning(this, tr("Could Not Save File"), tr("That file is open in another tab."));
                return false;
            }
        }
        QString error;
        if (!view.Save(path, error, encoding, [this] { return ConfirmEncodingReplacement(); }, ending)) {
            if (!error.isEmpty())
                QMessageBox::warning(this, tr("Could Not Save File"), error);
            return false;
        }
        view.setWindowTitle(path);
        UpdateEncodingChecks();
        RememberRecentFile(path, view.DiskEncoding());
        return true;
    }

    void UpdateEncodingChecks()
    {
        if (tabs_->currentWidget()) {
            const auto encoding = Current().FileEncoding();
            utf8EncodingAction_->setChecked(encoding == Encoding::Utf8);
            cp932EncodingAction_->setChecked(encoding == Encoding::Cp932);
            UpdateDocumentStatus();
        }
    }

    void ChooseSaveEncoding(Encoding encoding)
    {
        QString error;
        if (!Current().ChangeEncoding(encoding, error, [this] { return ConfirmEncodingReplacement(); }) &&
            !error.isEmpty()) {
            const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
            QMessageBox::warning(this, japanese ? QStringLiteral("文字コードを変更できません") :
                                                  QStringLiteral("Could Not Change Encoding"), error);
        }
        UpdateEncodingChecks();
    }

    bool ConfirmEncodingReplacement()
    {
        const bool japanese = settings_.value("view/language", "ja") == QStringLiteral("ja");
        return QMessageBox::warning(this,
            japanese ? QStringLiteral("保存文字コードの確認") : tr("Confirm Encoding Conversion"),
            japanese ? QStringLiteral("拡張Shift-JISで表せない文字があります。該当する文字を「??」に置き換えて続けますか？")
                     : tr("Some characters cannot be represented in Extended Shift-JIS. Replace them with “??” and continue?"),
            QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Ok;
    }

    bool ConfirmClose(Editor& view)
    {
        if (!view.Modified())
            return true;
        const auto choice = QMessageBox::question(
            this, tr("Unsaved Changes"), tr("Save changes to this tab?"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        return choice == QMessageBox::Discard || (choice == QMessageBox::Save && Save(view));
    }

    Editor& Current() { return *static_cast<Editor*>(tabs_->currentWidget()); }

    QSettings settings_{"SakuraEditorCross", "SakuraEditorCross"};
    bool persistRecent_;
    QList<RecentFile> recentFiles_;
    QAction* utf8EncodingAction_ = nullptr;
    QAction* cp932EncodingAction_ = nullptr;
    QAction* recentEmpty_ = nullptr;
    QAction* recentClear_ = nullptr;
    std::array<QAction*, recentLimit_> recentActions_{};
    QList<Command> commands_;
    std::array<QAction*, 20> alternateActions_{};
    QAction* beginMacroAction_ = nullptr;
    QAction* stopMacroAction_ = nullptr;
    QAction* playMacroAction_ = nullptr;
    Editor* recordingEditor_ = nullptr;
    sakura::EditMacro macro_;
    QAction* lineNumbersAction_ = nullptr;
    QAction* wrapAction_ = nullptr;
    QAction* rectangleAction_ = nullptr;
    QAction* syntaxAction_ = nullptr;
    QAction* markdownPreviewAction_ = nullptr;
    QHash<QString, QAction*> languageActions_;
#ifdef Q_OS_MAC
    MacMenuTranslator macMenuTranslator_;
    std::unique_ptr<QMenuBar> nativeMenu_;
#endif
    QMenu* helpMenu_ = nullptr;
    QLabel* positionStatus_ = nullptr;
    QLineEdit* searchBox_ = nullptr;
    QString lastSearch_;
    Qt::CaseSensitivity searchCase_ = Qt::CaseInsensitive;
    bool searchRegex_ = false;
    bool searchWrap_ = true;
    QTabWidget* tabs_ = new QTabWidget;
    QPointer<Editor> startupTab_;
    int nextTab_ = 1;
};
} // namespace

int main(int argc, char** argv)
{
    FileOpenApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Lilac Editor"));
    app.setApplicationVersion(QStringLiteral(LILAC_EDITOR_VERSION));
    QCommandLineParser arguments;
    arguments.addHelpOption();
    arguments.addOption(QCommandLineOption(QStringLiteral("smoke-test")));
    arguments.addPositionalArgument(QStringLiteral("file"), QStringLiteral("Text files to open."), QStringLiteral("[file...]"));
    arguments.process(app);
    const bool smokeTest = arguments.isSet(QStringLiteral("smoke-test"));
#ifdef Q_OS_MAC
    if (!SetMacApplicationIcon()) {
        qWarning("Could not load the bundled macOS application icon");
        if (smokeTest)
            return 1;
    }
#endif
    Window window(!smokeTest);
#ifdef Q_OS_MAC
    auto physicalKeys = CreateMacFunctionKeyFilter(
        [&window](int slot) { return window.TriggerFunctionSlot(slot); },
        [&window](QKeyCombination key) { return window.TriggerMacShortcut(key); });
    app.installNativeEventFilter(physicalKeys.get());
#endif
    window.show();
    app.OpenFilesWith([&window](const QStringList& paths) { window.OpenFiles(paths); });
    const auto paths = arguments.positionalArguments();
    window.OpenFiles(paths);
    if (smokeTest) {
        QTimer::singleShot(0, &window, [&] {
            const bool passed = window.SmokeTest(paths);
            qInfo(passed ? "GUI smoke test passed" : "GUI smoke test failed");
            app.exit(passed ? 0 : 1);
        });
    }
    return app.exec();
}
