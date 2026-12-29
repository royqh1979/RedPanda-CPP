/*
 * Copyright (C) 2026 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "cpprefactor.h"
#include <algorithm>
#include <QFile>
#include <qsynedit/document.h>
#include <qsynedit/cppidentifier.h>
#include <qt_utils/utils.h>
#include "../editor/editor.h"
#include "../settings.h"
#include "../syntaxermanager.h"
#include "../utils/file.h"
#include "../parser/parserutils.h"

using QSynedit::CharPos;

int SymbolReferenceResults::count() const
{
    int result = 0;
    for (const SymbolReferenceFile &file : files)
        result += file.references.count();
    return result;
}

CppRefactor::CppRefactor(
        std::shared_ptr<Project> project,
        ContentProvider contentProvider,
        EditorProvider editorProvider,
        QObject *parent)
    : QObject(parent),
      mProject(std::move(project)),
      mContentProvider(std::move(contentProvider)),
      mEditorProvider(std::move(editorProvider))
{
}

static PStatement findDestructorStatement(const PStatement &scope, const QString &command)
{
    for (PStatement sc = scope; sc; sc = sc->parentScope.lock()) {
        if (!isScopeStatement(sc))
            continue;
        const StatementMap &children = static_cast<const ScopeStatement *>(sc.get())->children;
        for (const PStatement &child : children.values(command)) {
            if (child && child->kind == StatementKind::Destructor)
                return child;
        }
    }
    return nullptr;
}

static PStatement findStatementAtTokenScope(
        const PCppParser &parser, const QString &evalFileName,
        const QString &scopeFileName, const QString &lineText,
        const QStringList &expression, int line, int ch)
{
    PStatement scope;
    if (PParsedFileInfo info = parser->findFileInfo(scopeFileName)) {
        scope = info->findScopeAt({line, ch});
        if (!scope || scope->kind == StatementKind::Class
                || scope->kind == StatementKind::Namespace
                || scope->kind == StatementKind::EnumType
                || scope->kind == StatementKind::EnumClassType) {
            const SourcePosition p{line, ch};
            for (auto it = info->statements().constBegin(); it != info->statements().constEnd(); ++it) {
                PStatement st = it.value().lock();
                if (st && st->kind == StatementKind::Parameter
                        && st->definition.fileName == scopeFileName
                        && st->definition.range.contains(p))
                    return st;
            }
        }
    }

    int anchor = qBound(0, ch, (int)lineText.size());
    if ((anchor >= lineText.size() || cppIdPartCodePointLen(lineText, anchor) == 0) && anchor > 0)
        --anchor;
    int tokenStart = anchor;
    while (tokenStart > 0 && cppIdPartCodePointLen(lineText, tokenStart - 1) > 0)
        --tokenStart;
    int tokenEnd = anchor;
    while (tokenEnd < lineText.size() && cppIdPartCodePointLen(lineText, tokenEnd) > 0)
        ++tokenEnd;
    const QString tokenText = lineText.mid(tokenStart, tokenEnd - tokenStart);

    int before = tokenStart - 1;
    while (before >= 0 && lineText.at(before).isSpace())
        --before;
    const bool afterTilde = !tokenText.isEmpty() && before >= 0
            && lineText.at(before) == QLatin1Char('~');
    if (afterTilde) {
        if (PStatement dtor = findDestructorStatement(scope, QLatin1Char('~') + tokenText))
            return dtor;
        PStatement fn = parser->findFunctionAt(scopeFileName, line);
        if (fn && fn->kind == StatementKind::Destructor)
            return fn;
    }

    PStatement statement = parser->findStatementOf(evalFileName, expression, scope);
    if (!statement)
        if (PStatement function = parser->findFunctionAt(scopeFileName, line))
            statement = parser->findStatementOf(evalFileName, expression, function);
    if (!statement && !tokenText.isEmpty())
        statement = parser->findStatementOf(evalFileName, QStringList{tokenText}, scope);

    if (statement && statement->kind == StatementKind::Function) {
        const SourcePosition p{line, ch};
        const auto hasPos = [&p](const PStatement &fn) {
            return (statementHasDefinition(fn) && fn->definition.range.contains(p))
                    || std::any_of(fn->declarations.constBegin(), fn->declarations.constEnd(),
                                   [&p](const StatementOccurrence &o) { return o.range.contains(p); });
        };
        if (!hasPos(statement)) {
            if (PParsedFileInfo info = parser->findFileInfo(scopeFileName)) {
                for (auto it = info->statements().constBegin(); it != info->statements().constEnd(); ++it) {
                    PStatement st = it.value().lock();
                    if (!st || st->kind != StatementKind::Function || st == statement
                            || st->command != tokenText)
                        continue;
                    if (hasPos(st))
                        return st;
                }
            }
        }
    }
    if (!statement && afterTilde) {
        PParsedFileInfo info = parser->findFileInfo(scopeFileName);
        if (info) {
            QSet<PStatement> matches;
            for (auto it = info->statements().constBegin(); it != info->statements().constEnd(); ++it) {
                PStatement st = it.value().lock();
                if (st && st->kind == StatementKind::Destructor
                        && st->command == QLatin1Char('~') + tokenText)
                    matches.insert(st);
            }
            if (matches.size() == 1)
                statement = *matches.begin();
        }
    }
    return statement;
}

static bool isKeywordOrExtensionToken(const QString &text)
{
    return lookupCppKeyword(hashIdentifierText(text), text) != CppKeyword::None;
}

static bool validNewIdentifier(Editor *editor, const QString &newWord)
{
    return editor && isValidCppIdentifier(newWord) && !isKeywordOrExtensionToken(newWord);
}

static bool nonRenameableKind(StatementKind kind)
{
    switch (kind) {
    case StatementKind::Destructor:
    case StatementKind::Operator:
    case StatementKind::OverloadedOperator:
    case StatementKind::LiteralOperator:
    case StatementKind::Keyword:
    case StatementKind::KeywordType:
    case StatementKind::Preprocessor:
    case StatementKind::Block:
    case StatementKind::Unknown:
    case StatementKind::UserCodeSnippet:
        return true;
    default:
        return false;
    }
}

static bool identifierCursorPos(const QString &lineText, const CharPos &pos, CharPos &outPos)
{
    if (pos.ch < 0 || pos.ch > lineText.size())
        return false;
    CppTokenizer tokenizer;
    tokenizer.tokenize({lineText});
    const CppTokenizer::Token *atToken = nullptr;
    const CppTokenizer::Token *beforeToken = nullptr;
    const bool onIdChar = pos.ch < lineText.size()
            && cppIdPartCodePointLen(lineText, pos.ch) > 0;
    for (const CppTokenizer::Token &tok : tokenizer.tokens()) {
        if (tok.kind == CppTokenizer::TokenKind::FileEnd
                || tok.kind == CppTokenizer::TokenKind::FileBoundary)
            continue;
        const int start = tok.position.column;
        const int end = start + (int)tok.text.size() - 1;
        if (onIdChar && pos.ch >= start && pos.ch <= end) {
            atToken = &tok;
            break;
        }
        if (end < pos.ch)
            beforeToken = &tok;
    }
    if (atToken) {
        if (atToken->kind != CppTokenizer::TokenKind::Identifier || isKeywordOrExtensionToken(atToken->text))
            return false;
        outPos = pos;
        return true;
    }
    if (!beforeToken || beforeToken->kind != CppTokenizer::TokenKind::Identifier
            || isKeywordOrExtensionToken(beforeToken->text))
        return false;
    if (pos.ch != beforeToken->position.column + (int)beforeToken->text.size())
        return false;
    outPos = {beforeToken->position.column, pos.line};
    return true;
}

static QString parentName(const PStatement &statement)
{
    PStatement parent = statement ? statement->parentScope.lock() : nullptr;
    return parent ? parent->fullName : QString();
}

static QStringList completeCallExpression(
        Editor *editor,
        QStringList expression,
        const CharPos &pos)
{
    CharPos wordBegin;
    CharPos wordEnd;
    if (getWordAtPosition(editor, pos, wordBegin, wordEnd,
                          Editor::WordPurpose::wpEvaluation).isEmpty())
        return expression;
    QString lineText = editor->lineText(pos.line);
    int next = wordEnd.ch;
    while (next < lineText.size() && lineText.at(next).isSpace())
        ++next;
    if (next >= lineText.size() || lineText.at(next) != '(')
        return expression;
    CppTokenizer tokenizer;
    tokenizer.tokenize({lineText.mid(next)});
    int depth = 0;
    for (const CppTokenizer::Token &token : tokenizer.tokens()) {
        expression.append(token.text);
        if (token.text == "(") {
            ++depth;
        } else if (token.text == ")" && --depth == 0) {
            return expression;
        }
    }
    return {};
}

bool CppRefactor::findOccurrences(
        Editor *editor, const CharPos &pos, SymbolReferenceResults &results)
{
    if (!editor || !editor->parser())
        return false;
    PStatement statement;
    SymbolReferenceScope scope;
    {
        if (!editor->parser()->freeze())
            return false;
        auto unfreeze = finally([&editor] {
            editor->parser()->unFreeze();
        });
        CharPos expressionPos;
        if (pos.line < 0 || pos.line >= editor->lineCount()
                || !identifierCursorPos(editor->lineText(pos.line), pos, expressionPos))
            return false;
        QStringList expression = CppExpressionExtractor::extract(
                    editor, editor->syntaxer(), expressionPos);
        expression = completeCallExpression(editor, expression, expressionPos);
        if (expression.isEmpty())
            return false;
        statement = findStatementAtTokenScope(
                    editor->parser(), editor->filename(), editor->filename(),
                    editor->lineText(pos.line), expression, pos.line, expressionPos.ch);
        if (!statement)
            return false;
        scope = statement->scope == StatementScope::Local
                || !editor->inProject() || !mProject
                ? SymbolReferenceScope::CurrentFile
                : SymbolReferenceScope::WholeProject;
    }
    return doFindOccurrences(editor, statement, {statement}, scope, results);
}

bool CppRefactor::findOccurrences(
        Editor *editor,
        const QString &keyword,
        const QString &scopeFullName,
        SymbolReferenceScope scope,
        SymbolReferenceResults &results)
{
    if (!editor || !editor->parser())
        return false;
    PStatement statement;
    {
        if (!editor->parser()->freeze())
            return false;
        auto unfreeze = finally([&editor] {
            editor->parser()->unFreeze();
        });
        if (!scopeFullName.isEmpty()) {
            PStatement scopeStatement = editor->parser()->findStatement(scopeFullName);
            if (!scopeStatement)
                return false;
            if (isScopeStatement(scopeStatement))
                statement = static_cast<ScopeStatement *>(scopeStatement.get())
                        ->children.value(keyword);
        } else {
            statement = editor->parser()->findStatement(keyword);
        }
        if (!statement)
            return false;
        if (statement->scope == StatementScope::Local)
            scope = SymbolReferenceScope::CurrentFile;
    }
    return doFindOccurrences(editor, statement, {statement}, scope, results);
}

static QStringView baseCommand(QStringView command)
{
    if (command.startsWith(QLatin1Char('~')))
        command = command.mid(1);
    const int angle = command.indexOf(QLatin1Char('<'));
    if (angle >= 0)
        command = command.left(angle);
    return command;
}

static bool sameOccurrence(
        const StatementOccurrence &left,
        const StatementOccurrence &right)
{
    return left.range.start.isValid() && right.range.start.isValid()
            && left.fileName == right.fileName
            && left.range.start == right.range.start;
}

static bool sharesOccurrence(
        const PStatement &left,
        const PStatement &right)
{
    for (const StatementOccurrence &leftDeclaration : left->declarations) {
        for (const StatementOccurrence &rightDeclaration : right->declarations) {
            if (sameOccurrence(leftDeclaration, rightDeclaration))
                return true;
        }
    }
    if (statementHasDefinition(left) && statementHasDefinition(right)
            && sameOccurrence(left->definition, right->definition))
        return true;
    return false;
}

static bool declarationNamePosition(
        const PStatement &statement,
        const QString &fileName,
        const SourcePosition &pos)
{
    auto containsName = [&](const StatementOccurrence &occurrence) {
        return occurrence.fileName == fileName
                && occurrence.range.start.line == pos.line
                && occurrence.range.contains(pos);
    };
    for (const StatementOccurrence &declaration : statement->declarations) {
        if (containsName(declaration))
            return true;
    }
    return statementHasDefinition(statement) && containsName(statement->definition);
}

static bool matchesTarget(
        const PStatement &tokenStatement,
        const PStatement &target,
        const QString &fileName,
        const SourcePosition &pos,
        const QString &token,
        ParserLanguage language)
{
    if (tokenStatement == target)
        return true;
    auto isTag = [](const PStatement &statement) {
        return statement && (statement->kind == StatementKind::Class
                             || isEnumDeclarationKind(statement->kind));
    };
    auto isAlias = [](const PStatement &statement) {
        return statement && (statement->kind == StatementKind::Typedef
                             || statement->kind == StatementKind::Alias);
    };
    if (language == ParserLanguage::C
            && ((isTag(target) && isAlias(tokenStatement))
                || (isAlias(target) && isTag(tokenStatement)))) {
        return false;
    }
    if (tokenStatement && sharesOccurrence(tokenStatement, target))
        return true;
    if (baseCommand(target->command) != QStringView(token))
        return false;
    if (tokenStatement && tokenStatement->kind != target->kind
            && tokenStatement->kind != StatementKind::Class
            && tokenStatement->kind != StatementKind::Constructor
            && tokenStatement->kind != StatementKind::Destructor)
        return false;
    return declarationNamePosition(target, fileName, pos);
}

static SymbolReferenceRole referenceRole(
        const PStatement &statement,
        const QString &fileName,
        const SourcePosition &pos);

struct RefPosKey {
    int line = 0;
    int ch = 0;
    int length = 0;

    bool operator==(const RefPosKey &other) const
    {
        return line == other.line && ch == other.ch && length == other.length;
    }
};

static uint qHash(const RefPosKey &key, uint seed = 0)
{
    return ::qHash(quint64(quint32(key.line))
                  ^ (quint64(quint32(key.ch)) << 21)
                  ^ (quint64(quint32(key.length)) << 42), seed);
}

struct FileIdentifierToken {
    int line = 0;
    int ch = 0;
    int length = 0;
    QString text;
};

struct RefactorFileScan {
    QString fileName;
    QByteArray encoding;
    NewlineType newlineType = NewlineType::Windows;
    QStringList lines;
    QSynedit::PSyntaxer syntaxer;
    QVector<QSynedit::PSyntaxState> lineEndStates;
    QVector<FileIdentifierToken> identifiers;
};

static std::shared_ptr<RefactorFileScan> scanRefactorFile(
        const QString &fileName, const QStringList &openContent,
        const CppRefactor::ContentProvider &contentProvider,
        const QByteArray &defaultEncoding, NewlineType defaultNewlineType,
        const QByteArray &fileEncodingHint = QByteArray(),
        bool *loadError = nullptr)
{
    auto scan = std::make_shared<RefactorFileScan>();
    scan->fileName = fileName;
    scan->encoding = defaultEncoding;
    scan->newlineType = defaultNewlineType;
    QStringList buffer;
    if (!openContent.isEmpty()) {
        scan->lines = openContent;
    } else if (contentProvider && contentProvider(fileName, buffer)) {
        scan->lines = std::move(buffer);
        if (fileExists(fileName)) {
            QSynedit::Document diskDoc;
            QByteArray diskEncoding;
            try {
                loadDocumentWithEncodingHint(diskDoc, fileName, fileEncodingHint, diskEncoding);
                scan->encoding = diskEncoding;
                scan->newlineType = diskDoc.getNewlineType();
            } catch (const FileError &) {
                if (loadError)
                    *loadError = true;
                return nullptr;
            }
        }
    } else if (!fileExists(fileName)) {
        return nullptr;
    } else {
        QSynedit::Document doc;
        QByteArray realEncoding;
        try {
            loadDocumentWithEncodingHint(doc, fileName, fileEncodingHint, realEncoding);
        } catch (const FileError &) {
            if (loadError)
                *loadError = true;
            return nullptr;
        }
        scan->lines = doc.content();
        scan->encoding = realEncoding;
        scan->newlineType = doc.getNewlineType();
    }
    if (scan->encoding.isEmpty() || scan->encoding == ENCODING_AUTO_DETECT
            || scan->encoding == ENCODING_PROJECT)
        scan->encoding = ENCODING_UTF8;

    scan->syntaxer = SyntaxerManager::getSyntaxer(QSynedit::ProgrammingLanguage::CPP);
    const int lineCount = scan->lines.size();
    scan->lineEndStates.resize(lineCount);
    QSynedit::PSyntaxState prevState;
    for (int line = 0; line < lineCount; ++line) {
        if (line == 0)
            scan->syntaxer->resetState();
        else
            scan->syntaxer->setState(prevState);
        scan->syntaxer->setLine(line, scan->lines.at(line), size_t(line));
        while (!scan->syntaxer->eol()) {
            int tokenPos = scan->syntaxer->getTokenPos();
            QString token = scan->syntaxer->getToken();
            QSynedit::PTokenAttribute attr = scan->syntaxer->getTokenAttribute();
            if (attr && scan->syntaxer->getTokenType() == QSynedit::TokenType::Identifier) {
                scan->identifiers.append({line, tokenPos, (int)token.length(), token});
            }
            scan->syntaxer->next();
        }
        prevState = scan->syntaxer->getState();
        scan->lineEndStates[line] = prevState;
    }
    return scan;
}

static QStringList completeCallTokens(const QString &lineText, int openParenIndex,
                               QStringList expression)
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({lineText.mid(openParenIndex)});
    int depth = 0;
    for (const CppTokenizer::Token &token : tokenizer.tokens()) {
        expression.append(token.text);
        if (token.text == "(") {
            ++depth;
        } else if (token.text == ")" && --depth == 0) {
            return expression;
        }
    }
    return {};
}

static SymbolReferenceFile matchFileIdentifiers(
        const RefactorFileScan &scan, const QVector<PStatement> &targets,
        const PCppParser &parser, const QString &contextFile)
{
    SymbolReferenceFile result;
    result.fileName = scan.fileName;
    result.encoding = scan.encoding;
    result.newlineType = scan.newlineType;
    QSet<QString> targetBaseNames;
    for (const PStatement &target : targets)
        targetBaseNames.insert(baseCommand(target->command).toString());

    int currentLine = -1;
    bool lineActive = false;
    for (const FileIdentifierToken &id : scan.identifiers) {
        if (id.line != currentLine) {
            currentLine = id.line;
            lineActive = parser->isLineInActiveBranch(scan.fileName, currentLine);
        }
        if (!lineActive || !targetBaseNames.contains(id.text))
            continue;

        CharPos pos{id.ch, id.line};
        QStringList expression = CppExpressionExtractor::extract(
                    scan.lines, scan.lineEndStates, scan.syntaxer, pos);
        const QString lineText = scan.lines.at(id.line);
        int next = id.ch + id.length;
        while (next < lineText.size() && lineText.at(next).isSpace())
            ++next;
        if (next < lineText.size() && lineText.at(next) == QLatin1Char('('))
            expression = completeCallTokens(lineText, next, expression);
        const QString evalFile = contextFile.isEmpty() ? scan.fileName : contextFile;
        PStatement tokenStatement = findStatementAtTokenScope(
                    parser, evalFile, scan.fileName, lineText, expression, id.line, id.ch);
        if (!tokenStatement && expression.size() == 1
                && (next == lineText.size() || lineText.at(next) != QLatin1Char('('))) {
            tokenStatement = parser->findStatement(expression.constFirst());
        }
        for (const PStatement &target : targets) {
            if (!matchesTarget(tokenStatement, target, scan.fileName,
                               {id.line, id.ch}, id.text, parser->language()))
                continue;
            result.references.append(
                        {scan.fileName, id.line, id.ch, id.length, lineText,
                         referenceRole(target, scan.fileName, {id.line, id.ch})});
            break;
        }
    }
    return result;
}

static SymbolReferenceRole referenceRole(
        const PStatement &statement,
        const QString &fileName,
        const SourcePosition &pos)
{
    for (const StatementOccurrence &declaration : statement->declarations) {
        if (declaration.fileName == fileName
                && declaration.range.start.line == pos.line
                && declaration.range.contains(pos))
            return SymbolReferenceRole::Declaration;
    }
    if (statementHasDefinition(statement)
            && statement->definition.fileName == fileName
            && statement->definition.range.start.line == pos.line
            && statement->definition.range.contains(pos))
        return SymbolReferenceRole::Definition;
    return SymbolReferenceRole::Reference;
}

bool CppRefactor::doFindOccurrences(
        Editor *editor,
        const PStatement &statement,
        const QVector<PStatement> &targets,
        SymbolReferenceScope scope,
        SymbolReferenceResults &results)
{
    PStatement parent = statement->parentScope.lock();
    results.symbol = statement->command;
    results.scopeFullName = parent ? parent->fullName : QString();
    results.scope = scope;
    results.targets = targets;
    results.files.clear();

    if (scope == SymbolReferenceScope::CurrentFile) {
        if (!editor->parser()->freeze())
            return false;
        auto unfreeze = finally([&editor] {
            editor->parser()->unFreeze();
        });
        bool loadError = false;
        std::shared_ptr<RefactorFileScan> scan = scanRefactorFile(
                    editor->filename(), editor->content(), mContentProvider,
                    editor->editorEncoding(), editor->getNewlineType(), QByteArray(), &loadError);
        if (loadError)
            return false;
        if (scan) {
            SymbolReferenceFile file = matchFileIdentifiers(*scan, targets, editor->parser(), QString());
            file.documentVersion = editor->document()->contentVersion();
            if (!file.references.isEmpty())
                results.files.append(file);
        }
    } else if (mProject) {
        return findOccurrencesInProject(editor, targets, results);
    }
    return true;
}



QVector<PStatement> CppRefactor::overloadsOf(
        Editor *editor, const CharPos &pos)
{
    if (!editor || !editor->parser())
        return {};
    if (!editor->parser()->freeze())
        return {};
    auto unfreeze = finally([&editor] {
        editor->parser()->unFreeze();
    });
    if (pos.line < 0 || pos.line >= editor->lineCount())
        return {};
    CharPos expressionPos;
    if (!identifierCursorPos(editor->lineText(pos.line), pos, expressionPos))
        return {};
    QStringList expression = CppExpressionExtractor::extract(
                editor, editor->syntaxer(), expressionPos);
    expression = completeCallExpression(editor, expression, expressionPos);
    if (expression.isEmpty())
        return {};
    PStatement statement = findStatementAtTokenScope(
                editor->parser(), editor->filename(), editor->filename(),
                editor->lineText(pos.line), expression, pos.line, expressionPos.ch);
    return overloadsOf(editor->parser(), statement);
}

QVector<PStatement> CppRefactor::overloadsOf(
        const PCppParser &parser,
        const PStatement &statement) const
{
    QVector<PStatement> result;
    if (!statement)
        return result;
    PStatement parent = statement->parentScope.lock();
    const StatementMap &siblings = parser->statementList().childrenStatements(parent);
    for (const PStatement &sibling : siblings.values(statement->command)) {
        if (sibling && (sibling->kind == StatementKind::Function
                        || sibling->kind == StatementKind::OverloadedOperator
                        || sibling->kind == StatementKind::LiteralOperator))
            result.append(sibling);
    }
    return result;
}

static bool isFunction(const PStatement &statement)
{
    return statement && (statement->kind == StatementKind::Function
                         || statement->kind == StatementKind::OverloadedOperator
                         || statement->kind == StatementKind::LiteralOperator);
}

static bool sameFunctionSignature(
        const PStatement &left,
        const PStatement &right)
{
    if (!isFunction(left) || !isFunction(right))
        return false;
    auto *normalLeft = static_cast<const FunctionStatement *>(left.get());
    auto *normalRight = static_cast<const FunctionStatement *>(right.get());
    return normalLeft->normalizedArgs == normalRight->normalizedArgs
            && left->properties.testFlag(StatementProperty::Const)
                == right->properties.testFlag(StatementProperty::Const)
            && left->properties.testFlag(StatementProperty::LvalueReference)
                == right->properties.testFlag(StatementProperty::LvalueReference)
            && left->properties.testFlag(StatementProperty::RvalueReference)
                == right->properties.testFlag(StatementProperty::RvalueReference);
}

static bool sameSignature(
        const PStatement &left,
        const PStatement &right)
{
    return left && right && left->command == right->command
            && sameFunctionSignature(left, right);
}

static bool hasCallableSignature(const PStatement &statement)
{
    return isFunction(statement)
            || (statement && (isConstructorOrDestructorKind(statement->kind)));
}

static bool hasAnonymousNamespaceScope(const PStatement &statement)
{
    PStatement parent = statement ? statement->parentScope.lock() : nullptr;
    while (parent) {
        if (parent->kind == StatementKind::Namespace && parent->command.isEmpty())
            return true;
        parent = parent->parentScope.lock();
    }
    return false;
}

struct SymbolIdentity {
    StatementKind kind;
    QString fullName;
    QString parentFullName;
    StatementScope scope;
    bool internalLinkage;
    bool externalDeclaration;
    QString normalizedArgs;
    bool isConst;
    bool isLvalueReference;
    bool isRvalueReference;
    QVector<StatementOccurrence> occurrences;
    QString translationUnit;
};

static SymbolIdentity symbolIdentity(
        const PStatement &statement,
        ParserLanguage language)
{
    SymbolIdentity result{
        statement->kind, statement->fullName, parentName(statement), statement->scope,
        (statement->scope == StatementScope::Global && statementIsStatic(statement))
                || hasAnonymousNamespaceScope(statement),
        false, QString(), false, false, false, {}, QString()
    };
    for (const StatementOccurrence &declaration : statement->declarations)
        result.occurrences.append(declaration);
    if (statementHasDefinition(statement))
        result.occurrences.append(statement->definition);
    if (statement->kind != StatementKind::Namespace
            && statement->kind != StatementKind::InlineAlias) {
        const auto *normal = static_cast<const Statement *>(statement.get());
        result.externalDeclaration = normal->declSpecifierProperties.testFlag(
                    DeclSpecifierProperty::Extern);
        if (language == ParserLanguage::CPlusPlus
                && statement->scope == StatementScope::Global
                && !result.externalDeclaration
                && (statement->kind == StatementKind::Variable
                    || statement->kind == StatementKind::GlobalVariable)
                && (normal->typeInfo.qualifiers.testFlag(TypeQualifier::Const)
                    || normal->declSpecifierProperties.testFlag(
                        DeclSpecifierProperty::Constexpr)))
            result.internalLinkage = true;
        if (hasCallableSignature(statement)) {
            result.normalizedArgs = static_cast<const FunctionStatement *>(statement.get())->normalizedArgs;
            result.isConst = statement->properties.testFlag(StatementProperty::Const);
            result.isLvalueReference = statement->properties.testFlag(
                        StatementProperty::LvalueReference);
            result.isRvalueReference = statement->properties.testFlag(
                        StatementProperty::RvalueReference);
        }
    }
    return result;
}

static bool matchesSymbolIdentity(
        const PStatement &statement,
        const SymbolIdentity &identity,
        const QString &translationUnit,
        ParserLanguage language)
{
    if (!statement || statement->kind != identity.kind)
        return false;
    if (!statement->command.startsWith("__RED_PANDA_IDE__")
            && statement->fullName != identity.fullName)
        return false;
    SymbolIdentity candidate = symbolIdentity(statement, language);
    if (hasCallableSignature(statement)
            && (candidate.normalizedArgs != identity.normalizedArgs
                || candidate.isConst != identity.isConst
                || candidate.isLvalueReference != identity.isLvalueReference
                || candidate.isRvalueReference != identity.isRvalueReference))
        return false;
    if (statement->command.startsWith("__RED_PANDA_IDE__")) {
        if (candidate.parentFullName != identity.parentFullName)
            return false;
        for (const StatementOccurrence &left : candidate.occurrences) {
            for (const StatementOccurrence &right : identity.occurrences) {
                if (sameOccurrence(left, right))
                    return true;
            }
        }
        return false;
    }
    if (candidate.fullName != identity.fullName)
        return false;
    if (candidate.scope == StatementScope::Local && !candidate.externalDeclaration)
        return false;
    if (candidate.internalLinkage != identity.internalLinkage)
        return false;
    return !candidate.internalLinkage || identity.translationUnit == translationUnit;
}

static QVector<PStatement> equivalentTargetsInCurrentParse(
        const PCppParser &parser,
        const QVector<SymbolIdentity> &identities,
        const QString &translationUnit)
{
    QVector<PStatement> result;
    parser->statementList().forEachStatement([&](const PStatement &candidate) {
        for (const SymbolIdentity &identity : identities) {
            if (matchesSymbolIdentity(candidate, identity, translationUnit,
                                      parser->language())) {
                result.append(candidate);
                break;
            }
        }
    });
    return result;
}

bool CppRefactor::findOccurrencesInProject(
        Editor *editor,
        const QVector<PStatement> &targets,
        SymbolReferenceResults &results)
{
    PCppParser parser = editor->parser();
    QVector<SymbolIdentity> identities;
    {
        if (!parser->freeze())
            return false;
        auto unfreeze = finally([&parser] {
            parser->unFreeze();
        });
        for (const PStatement &target : targets) {
            SymbolIdentity identity = symbolIdentity(target, parser->language());
            identity.translationUnit = editor->contextFile().isEmpty()
                    ? editor->filename() : editor->contextFile();
            identities.append(identity);
        }
    }

    QStringList translationUnits;
    QHash<QString, QByteArray> unitEncodingHints;
    const QByteArray projectEncoding = mProject->options().encoding;
    for (const PProjectUnit &unit : mProject->unitList()) {
        if (isC_CPPSourceFile(getFileType(unit->fileName())))
            translationUnits.append(unit->fileName());
        QByteArray encoding = unit->encoding();
        if (encoding.isEmpty() || encoding == ENCODING_PROJECT)
            encoding = projectEncoding;
        unitEncodingHints.insert(unit->fileName(), encoding);
    }
    if (translationUnits.isEmpty())
        translationUnits.append(editor->filename());

    QHash<QString, int> resultFileIndex;
    QVector<QSet<RefPosKey>> resultPosSets;
    for (int i = 0; i < results.files.size(); ++i) {
        const SymbolReferenceFile &existing = results.files.at(i);
        if (!resultFileIndex.contains(existing.fileName))
            resultFileIndex.insert(existing.fileName, i);
        QSet<RefPosKey> posSet;
        for (const SymbolReference &r : existing.references)
            posSet.insert({r.line, r.ch, r.length});
        resultPosSets.append(std::move(posSet));
    }

    const quint64 token = parser->freezeBlocking();
    Q_ASSERT_X(token != 0, "findOccurrencesInProject",
               "unexpected concurrent blocking session");
    if (token == 0)
        return false;
    auto releaseToken = finally([&parser, token] {
        parser->unFreezeBlocking(token);
    });
    auto restoreCurrentParse = finally([&parser, &editor, token] {
        parser->parseFileBlocking(token, editor->filename(),
                                  editor->contextFile(), false);
    });
    QHash<QString, std::shared_ptr<RefactorFileScan>> scanCache;
    for (const QString &translationUnit : translationUnits) {
        parser->parseFileBlocking(token, translationUnit, "", false);
        QVector<PStatement> currentTargets = equivalentTargetsInCurrentParse(
                    parser, identities, translationUnit);
        if (currentTargets.isEmpty())
            continue;
        QStringList files{translationUnit};
        QStringList includedFiles = parser->getIncludedFiles(translationUnit).values();
        std::sort(includedFiles.begin(), includedFiles.end());
        files.append(includedFiles);
        for (const QString &fileName : files) {
            std::shared_ptr<RefactorFileScan> &scanSlot = scanCache[fileName];
            if (!scanSlot) {
                const QStringList openContent = fileName == editor->filename()
                        ? editor->content() : QStringList();
                QByteArray encodingHint = unitEncodingHints.value(fileName);
                if (encodingHint.isEmpty() || encodingHint == ENCODING_PROJECT)
                    encodingHint = projectEncoding;
                bool loadError = false;
                scanSlot = scanRefactorFile(fileName, openContent, mContentProvider,
                                            ENCODING_UTF8, NewlineType::Windows, encodingHint,
                                            &loadError);
                if (loadError)
                    return false;
            }
            if (!scanSlot)
                continue;
            SymbolReferenceFile file = matchFileIdentifiers(
                        *scanSlot, currentTargets, parser, translationUnit);
            if (file.references.isEmpty())
                continue;
            if (mEditorProvider) {
                Editor *openEditor = mEditorProvider(fileName);
                if (openEditor)
                    file.documentVersion = openEditor->document()->contentVersion();
            }
            if (fileName == editor->filename())
                file.documentVersion = editor->document()->contentVersion();
            auto indexIt = resultFileIndex.constFind(fileName);
            if (indexIt == resultFileIndex.constEnd()) {
                const int newIndex = results.files.size();
                resultFileIndex.insert(fileName, newIndex);
                QSet<RefPosKey> posSet;
                for (const SymbolReference &r : file.references)
                    posSet.insert({r.line, r.ch, r.length});
                resultPosSets.append(std::move(posSet));
                results.files.append(std::move(file));
                continue;
            }
            const int idx = indexIt.value();
            QSet<RefPosKey> &posSet = resultPosSets[idx];
            QVector<SymbolReference> &dst = results.files[idx].references;
            for (const SymbolReference &reference : file.references) {
                const RefPosKey key{reference.line, reference.ch, reference.length};
                if (posSet.contains(key))
                    continue;
                posSet.insert(key);
                dst.append(reference);
            }
        }
    }
    return true;
}

static bool hasRenameNameConflict(
        const PCppParser &parser,
        const QVector<PStatement> &targets,
        const QString &newWord)
{
    QSet<PStatement> targetSet(targets.begin(), targets.end());
    for (const PStatement &target : targets) {
        QVector<PStatement> scopes{target->parentScope.lock()};
        if (target->kind == StatementKind::Class)
            scopes.append(target);
        for (const PStatement &scope : scopes) {
            const StatementMap &siblings = parser->statementList().childrenStatements(scope);
            for (const PStatement &candidate : siblings.values(newWord)) {
                if (!candidate || targetSet.contains(candidate))
                    continue;
                if (isFunction(target) && isFunction(candidate)
                        && !sameFunctionSignature(target, candidate))
                    continue;
                return true;
            }
        }
    }
    return false;
}

static QString normalizedBaseName(QString name)
{
    name = name.trimmed();
    for (const QString &prefix : {"public ", "protected ", "private ", "virtual "}) {
        if (name.startsWith(prefix))
            name = name.mid(prefix.size()).trimmed();
    }
    if (name.startsWith("::"))
        name = name.mid(2);
    int angle = name.indexOf('<');
    if (angle >= 0)
        name.truncate(angle);
    return name.trimmed();
}

static PStatement findClass(
        const PCppParser &parser,
        const PStatement &classStatement,
        const QString &name)
{
    if (!classStatement)
        return nullptr;
    PStatement result;
    parser->statementList().forEachStatement([&](const PStatement &candidate) {
        if (!result && candidate->kind == StatementKind::Class
                && (candidate->fullName == name || candidate->command == name)) {
            result = candidate;
        }
    });
    return result;
}

void CppRefactor::collectOverrides(
        const PCppParser &parser,
        const PStatement &statement,
        QSet<PStatement> &targets,
        QSet<PStatement> &visited) const
{
    if (!statement || visited.contains(statement))
        return;
    visited.insert(statement);
    targets.insert(statement);
    PStatement parent = statement->parentScope.lock();
    if (!parent || parent->kind != StatementKind::Class)
        return;
    auto *normalParent = static_cast<ClassStatement *>(parent.get());

    for (const QString &baseName : normalParent->baseClasses) {
        PStatement base = findClass(parser, parent, normalizedBaseName(baseName));
        if (!base)
            continue;
        for (const PStatement &candidate : parser->statementList().childrenStatements(base)
                 .values(statement->command)) {
            if (sameSignature(statement, candidate))
                collectOverrides(parser, candidate, targets, visited);
        }
    }

    parser->statementList().forEachStatement([&](const PStatement &derived) {
        if (derived->kind != StatementKind::Class)
            return;
        auto *normalDerived = static_cast<ClassStatement *>(derived.get());
        bool inherits = false;
        for (const QString &baseName : normalDerived->baseClasses) {
            QString normalized = normalizedBaseName(baseName);
            if (normalized == parent->fullName || normalized == parent->command) {
                inherits = true;
                break;
            }
        }
        if (!inherits)
            return;
        for (const PStatement &candidate : normalDerived->children.values(statement->command)) {
            if (sameSignature(statement, candidate))
                collectOverrides(parser, candidate, targets, visited);
        }
    });
}

QVector<PStatement> CppRefactor::collectClassTargets(
        const PCppParser &parser,
        const PStatement &classStatement) const
{
    QSet<PStatement> targets;
    if (!classStatement)
        return {};
    parser->statementList().forEachStatement([&](const PStatement &candidate) {
        if (candidate->kind == StatementKind::Class
                && baseCommand(candidate->command) == QStringView(classStatement->command)
                && parentName(candidate) == parentName(classStatement)) {
            targets.insert(candidate);
        }
    });
    parser->statementList().forEachStatement([&](const PStatement &candidate) {
        if ((isConstructorOrDestructorKind(candidate->kind))
                && targets.contains(candidate->parentScope.lock())) {
            targets.insert(candidate);
        }
    });
    return QVector<PStatement>::fromList(targets.values());
}

QVector<PStatement> CppRefactor::collectRenameTargets(
        const PCppParser &parser,
        const PStatement &statement,
        const std::optional<QVector<PStatement>> &selectedOverloads) const
{
    if (statement->kind == StatementKind::Class)
        return collectClassTargets(parser, statement);
    if (isConstructorOrDestructorKind(statement->kind)) {
        return collectClassTargets(parser, statement->parentScope.lock());
    }
    if (!isFunction(statement))
        return {statement};

    QSet<PStatement> targets;
    QSet<PStatement> visited;
    QVector<PStatement> selected = selectedOverloads
            ? *selectedOverloads : overloadsOf(parser, statement);
    for (const PStatement &overload : selected)
        collectOverrides(parser, overload, targets, visited);
    return QVector<PStatement>::fromList(targets.values());
}

static RenameResult validateReferencesInEditor(
        Editor *editor,
        const SymbolReferenceFile &file)
{
    if (file.fileName != editor->filename()
            || file.documentVersion != editor->document()->contentVersion())
        return RenameResult::ContentChanged;
    for (const SymbolReference &reference : file.references) {
        if (reference.line < 0 || reference.line >= editor->lineCount()
                || reference.ch < 0 || reference.length < 0)
            return RenameResult::ContentChanged;
        QString lineText = editor->lineText(reference.line);
        if (reference.ch + reference.length > lineText.size()
                || reference.lineText.mid(reference.ch, reference.length)
                    != lineText.mid(reference.ch, reference.length))
            return RenameResult::ContentChanged;
    }
    return RenameResult::Success;
}

RenameResult CppRefactor::renameReferencesInEditor(
        Editor *editor,
        const SymbolReferenceFile &file,
        const QString &newWord)
{
    RenameResult validation = validateReferencesInEditor(editor, file);
    if (validation != RenameResult::Success)
        return validation;
    QVector<SymbolReference> references = file.references;
    std::sort(references.begin(), references.end(),
              [](const SymbolReference &left, const SymbolReference &right) {
        if (left.line != right.line)
            return left.line > right.line;
        return left.ch > right.ch;
    });
    editor->clearSelection();
    editor->beginEditing();
    auto endEditing = finally([&editor] {
        editor->setCaretPos(editor->ensureCharPosValid(editor->caretPos()));
        editor->endEditing();
    });
    for (const SymbolReference &reference : references) {
        QSynedit::DocumentMatch match{
            {reference.ch, reference.line}, reference.length,
            editor->document()->contentVersion()};
        if (!editor->replaceMatch(match, newWord))
            return RenameResult::ContentChanged;
    }
    return RenameResult::Success;
}

RenameResult CppRefactor::prepareRename(
        Editor *editor,
        const CharPos &pos,
        const QString &newWord,
        const std::optional<QVector<PStatement>> &selectedOverloads,
        SymbolReferenceResults &results)
{
    if (!editor || !validNewIdentifier(editor, newWord))
        return RenameResult::InvalidInput;
    if (!editor->parser())
        return RenameResult::ParserUnavailable;
    PStatement oldStatement;
    QVector<PStatement> targets;
    SymbolReferenceScope scope;
    {
        if (!editor->parser()->freeze())
            return RenameResult::ParserUnavailable;
        auto unfreeze = finally([&editor] {
            editor->parser()->unFreeze();
        });
        CharPos expressionPos;
        if (pos.line < 0 || pos.line >= editor->lineCount()
                || !identifierCursorPos(editor->lineText(pos.line), pos, expressionPos))
            return RenameResult::InvalidInput;
        QStringList expression = CppExpressionExtractor::extract(
                    editor, editor->syntaxer(), expressionPos);
        expression = completeCallExpression(editor, expression, expressionPos);
        if (expression.isEmpty())
            return RenameResult::NotRenameable;
        oldStatement = findStatementAtTokenScope(
                    editor->parser(), editor->filename(), editor->filename(),
                    editor->lineText(pos.line), expression, pos.line, expressionPos.ch);
        if (!oldStatement)
            return RenameResult::SymbolNotFound;
        if (nonRenameableKind(oldStatement->kind))
            return RenameResult::NotRenameable;

        targets = collectRenameTargets(
                    editor->parser(), oldStatement, selectedOverloads);
        if (targets.isEmpty())
            return RenameResult::NoSelection;
        scope = oldStatement->scope == StatementScope::Local
                || !editor->inProject() || !mProject
                ? SymbolReferenceScope::CurrentFile
                : SymbolReferenceScope::WholeProject;
        auto allowedFile = [&](const QString &fileName) {
            return scope == SymbolReferenceScope::CurrentFile
                    ? fileName == editor->filename()
                    : mProject->inProject(fileName);
        };
        for (const PStatement &statement : targets) {
            for (const StatementOccurrence &declaration : statement->declarations) {
                if (!allowedFile(declaration.fileName))
                    return RenameResult::OutsideAllowedScope;
            }
            if (statementHasDefinition(statement)
                    && !allowedFile(statement->definition.fileName))
                return RenameResult::OutsideAllowedScope;
        }
        if (hasRenameNameConflict(editor->parser(), targets, newWord))
            return RenameResult::NameConflict;
    }
    if (!doFindOccurrences(editor, oldStatement, targets, scope, results)) {
        results.files.clear();
        return RenameResult::EncodingError;
    }
    if (results.files.isEmpty())
        return RenameResult::SymbolNotFound;
    for (const SymbolReferenceFile &file : results.files) {
        if (scope == SymbolReferenceScope::CurrentFile
                && file.fileName != editor->filename())
            return RenameResult::OutsideAllowedScope;
        if (scope == SymbolReferenceScope::WholeProject
                && !mProject->inProject(file.fileName))
            return RenameResult::OutsideAllowedScope;
    }
    return RenameResult::Success;
}

RenameResult CppRefactor::applyRename(
        Editor *editor,
        const SymbolReferenceResults &results,
        const QString &newWord)
{
    if (!editor || !validNewIdentifier(editor, newWord))
        return RenameResult::InvalidInput;
    if (!editor->parser() || !editor->parser()->freeze())
        return RenameResult::ParserUnavailable;
    auto unfreeze = finally([&editor] {
        editor->parser()->unFreeze();
    });
    struct PreparedFile {
        SymbolReferenceFile file;
        Editor *editor = nullptr;
        std::shared_ptr<Editor> ownedEditor;
        QByteArray originalBytes;
        bool existed = false;
        bool needsSave = false;
    };
    QVector<PreparedFile> prepared;
    for (const SymbolReferenceFile &file : results.files) {
        PreparedFile item;
        item.file = file;
        if (file.fileName == editor->filename()) {
            item.editor = editor;
        } else if (mEditorProvider) {
            item.editor = mEditorProvider(file.fileName);
        }
        if (!item.editor) {
            item.ownedEditor = std::make_shared<Editor>();
            item.editor = item.ownedEditor.get();
            item.editor->setEditorSettings(&pSettings->editor());
            FileType fileType = getFileType(file.fileName);
            if (!isC_CPPSourceFile(fileType))
                fileType = FileType::CCppHeader;
            item.editor->setFileType(fileType);
            item.editor->setFilename(file.fileName);
            item.editor->setSyntaxer(SyntaxerManager::getSyntaxer(
                        QSynedit::ProgrammingLanguage::CPP));
            item.existed = fileExists(file.fileName);
            if (item.existed) {
                QFile original(file.fileName);
                if (!original.open(QIODevice::ReadOnly))
                    return RenameResult::FileAccess;
                item.originalBytes = original.readAll();
            }
            QStringList buffer;
            if (mContentProvider && mContentProvider(file.fileName, buffer)) {
                item.editor->setEditorEncoding(file.encoding);
                item.editor->loadContent(buffer);
                item.editor->setNewlineType(file.newlineType);
            } else {
                if (!item.existed)
                    return RenameResult::FileAccess;
                QByteArray realEncoding;
                try {
                    loadDocumentWithEncodingHint(*item.editor->document(), file.fileName,
                                                 file.encoding, realEncoding);
                } catch (const QSynedit::BinaryFileError &) {
                    return RenameResult::EncodingError;
                } catch (const FileError &) {
                    return RenameResult::FileAccess;
                }
                item.editor->setNewlineType(file.newlineType);
            }
            item.file.documentVersion = item.editor->document()->contentVersion();
            item.needsSave = true;
        }
        RenameResult validation = validateReferencesInEditor(item.editor, item.file);
        if (validation != RenameResult::Success)
            return validation;
        prepared.append(item);
    }
    if (prepared.isEmpty())
        return RenameResult::SymbolNotFound;

    QVector<QPair<Editor *, bool>> savedAutoReparse;
    for (const PreparedFile &item : prepared) {
        if (!item.editor)
            continue;
        bool exists = false;
        for (const auto &entry : savedAutoReparse) {
            if (entry.first == item.editor) {
                exists = true;
                break;
            }
        }
        if (exists)
            continue;
        savedAutoReparse.append({item.editor, item.editor->autoReparseEnabled()});
        item.editor->setAutoReparseEnabled(false);
    }
    auto restoreAutoReparse = finally([&savedAutoReparse] {
        for (const auto &entry : savedAutoReparse) {
            if (entry.first)
                entry.first->setAutoReparseEnabled(entry.second);
        }
    });
    QVector<PreparedFile *> applied;
    QVector<PreparedFile *> saved;
    auto rollback = [&] {
        for (auto it = applied.rbegin(); it != applied.rend(); ++it) {
            if (!(*it)->ownedEditor)
                (*it)->editor->undo();
        }
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            if ((*it)->existed) {
                QFile output((*it)->file.fileName);
                if (output.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    output.write((*it)->originalBytes);
            } else {
                QFile::remove((*it)->file.fileName);
            }
        }
    };
    for (PreparedFile &item : prepared) {
        RenameResult result = renameReferencesInEditor(item.editor, item.file, newWord);
        if (result != RenameResult::Success) {
            rollback();
            return result;
        }
        applied.append(&item);
        if (item.needsSave) {
            saved.append(&item);
            QFile output(item.file.fileName);
            QByteArray saveEncoding = item.file.encoding;
            if (saveEncoding.isEmpty() || saveEncoding == ENCODING_AUTO_DETECT
                    || saveEncoding == ENCODING_PROJECT || saveEncoding == ENCODING_ASCII)
                saveEncoding = ENCODING_UTF8;
            QByteArray realEncoding;
            try {
                item.editor->saveToFile(output, saveEncoding, realEncoding);
            } catch (const FileError &) {
                rollback();
                return RenameResult::FileAccess;
            }
            output.close();
        }
    }
    return RenameResult::Success;
}

RenameResult CppRefactor::renameSymbol(
        Editor *editor,
        const CharPos &pos,
        const QString &newWord,
        const std::optional<QVector<PStatement>> &selectedOverloads)
{
    SymbolReferenceResults results;
    RenameResult result = prepareRename(
                editor, pos, newWord, selectedOverloads, results);
    if (result != RenameResult::Success)
        return result;
    return applyRename(editor, results, newWord);
}

RenameResult CppRefactor::renameUndefinedLocalVariable(
        Editor *editor,
        const CharPos &pos,
        const QString &newWord)
{
    if (!editor || !validNewIdentifier(editor, newWord))
        return RenameResult::InvalidInput;
    if (!editor->parser())
        return RenameResult::ParserUnavailable;
    if (!editor->parser()->freeze())
        return RenameResult::ParserUnavailable;
    auto unfreeze = finally([&editor] {
        editor->parser()->unFreeze();
    });
    PStatement scope = editor->parser()->findScopeStatement(
                editor->filename(), pos.line, pos.ch);
    if (!scope || (scope->kind != StatementKind::Function
                   && scope->kind != StatementKind::Constructor
                   && scope->kind != StatementKind::Destructor
                   && scope->kind != StatementKind::Lambda))
        return RenameResult::NotInScope;
    StatementOccurrence scopeDefinition = statementDefinitionForNavigation(scope);
    if (scopeDefinition.fileName != editor->filename())
        return RenameResult::OutsideAllowedScope;

    CharPos expressionPos = pos;
    if (cppIdStartCodePointLen(editor->lineText(pos.line), pos.ch) == 0)
        expressionPos.ch--;
    if (expressionPos.ch < 0)
        return RenameResult::InvalidInput;
    QStringList expression = CppExpressionExtractor::extract(
                editor, editor->syntaxer(), expressionPos);
    if (expression.size() != 1)
        return RenameResult::InvalidInput;
    QString oldVarName = expression.front();
    if (editor->parser()->findStatementOf(
                editor->filename(), expression, pos.line, expressionPos.ch))
        return RenameResult::SymbolNotFound;
    if (editor->parser()->findStatementOf(
                editor->filename(), {newWord}, pos.line, expressionPos.ch))
        return RenameResult::NameConflict;

    QSynedit::PSyntaxer syntaxer = SyntaxerManager::getSyntaxer(
                QSynedit::ProgrammingLanguage::CPP);
    const bool oldAutoReparse = editor->autoReparseEnabled();
    editor->setAutoReparseEnabled(false);
    auto restoreAutoReparse = finally([editor, oldAutoReparse] {
        editor->setAutoReparseEnabled(oldAutoReparse);
    });
    editor->clearSelection();
    editor->beginEditing();
    for (int line = scopeDefinition.range.start.line;
         line < editor->lineCount(); ++line) {
        bool inScope = false;
        const int startLineProbe = line == scopeDefinition.range.start.line
                ? qMax(0, editor->lineText(line).indexOf('{') + 1) : 0;
        PStatement currentScope = editor->parser()->findScopeStatement(
                    editor->filename(), line, startLineProbe);
        while (currentScope) {
            if (currentScope == scope) {
                inScope = true;
                break;
            }
            currentScope = currentScope->parentScope.lock();
        }
        if (!inScope)
            break;
        QString oldLine = editor->lineText(line);
        QString newLine;
        editor->startParseLine(syntaxer.get(), line);
        while (!syntaxer->eol()) {
            QString token = syntaxer->getToken();
            if (token == oldVarName) {
                CharPos tokenPos{syntaxer->getTokenPos(), line};
                QStringList tokenExpression = CppExpressionExtractor::extract(
                            editor, editor->syntaxer(), tokenPos);
                if (tokenExpression.size() == 1
                        && !editor->parser()->findStatementOf(
                            editor->filename(), tokenExpression, line, tokenPos.ch))
                    token = newWord;
            }
            newLine += token;
            syntaxer->next();
        }
        if (newLine != oldLine)
            editor->replaceLine(line, newLine);
    }
    editor->setCaretPos(editor->ensureCharPosValid(editor->caretPos()));
    editor->endEditing();
    return RenameResult::Success;
}
