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
#include "cppsyntaxparser.h"

#include <QStringList>
#include <qsynedit/cppidentifier.h>
#ifdef PARSER_DEBUG_LOG
#include <QDebug>
#endif

namespace {
QString readBalanced(TokenCursor &cursor)
{
    QString result;
    int target = cursor.current().matchingBracketIndex;
    while (!cursor.atEnd() && cursor.index() < target) {
        result += cursor.currentText();
        cursor.advance();
    }
    if (!cursor.atEnd()
            && cursor.current().kind != CppTokenizer::TokenKind::FileBoundary) {
        result += cursor.currentText();
        cursor.advance();
    }
    return result;
}

void appendTokenImpl(QString &target, QStringView text)
{
    if (!target.isEmpty() && !text.isEmpty()
            && isCppIdPartChar(target.back())
            && isCppIdPartChar(text.front()))
        target += QLatin1Char(' ');
    target.append(text);
}

void appendToken(QString &target, const QString &text)
{
    appendTokenImpl(target, QStringView(text));
}

void appendToken(QString &target, QStringView text)
{
    appendTokenImpl(target, text);
}

int matchedScopeClose(TokenCursor &cursor)
{
    if (cursor.matchScope() != TokenCursor::MatchScope::SameFile)
        return -1;
    int closeIndex = cursor.current().matchingBracketIndex;
    Q_ASSERT(closeIndex > cursor.index());
    Q_ASSERT(cursor.peek(closeIndex - cursor.index()).text == QLatin1String("}"));
    return closeIndex;
}

class ScopeRecovery
{
public:
    ScopeRecovery(TokenCursor &cursor, int closeIndex,
                  const QString &rootFileName, const char *scopeKind)
        : mCursor(cursor), mCloseIndex(closeIndex), mScopeKind(scopeKind),
          mInInclude(!rootFileName.isEmpty() && cursor.current().fileName != rootFileName)
    {
    }

    ~ScopeRecovery()
    {
        if (mCloseIndex < 0 || mCursor.index() <= mCloseIndex)
            return;
#ifdef PARSER_DEBUG_LOG
        qDebug() << "Parser scope recovery:" << mScopeKind
                 << mCursor.current().fileName << mCursor.current().pos.line
                 << mCursor.index() << "->" << mCloseIndex;
#endif
        Q_ASSERT_X(!mInInclude, "scope recovery",
                   "declaration parser consumed past a scope boundary in an included file");
        mCursor.restore({mCloseIndex, 0});
        Q_ASSERT(mCursor.index() == mCloseIndex);
        Q_ASSERT(mCursor.currentText() == QLatin1String("}"));
    }

private:
    TokenCursor &mCursor;
    int mCloseIndex;
    const char *mScopeKind;
    bool mInInclude;
};
}

CppSyntaxParser::CppSyntaxParser(
        TokenCursor &cursor, const CppParsingOptions &options,
        AnonymousTypeNameGenerator anonymousTypeNameGenerator,
        QStringViewHashMap<QString> *stringPool)
    : mCursor(cursor), mDeclarationParser(cursor, options, anonymousTypeNameGenerator, stringPool),
      mRootFileName(cursor.current().fileName),
      mAnonymousTypeNameGenerator(std::move(anonymousTypeNameGenerator)), mAnonymousTypeId(0)
{
    if (!mAnonymousTypeNameGenerator) {
        mAnonymousTypeNameGenerator = [this] {
            return QString("__RED_PANDA_IDE__%1").arg(++mAnonymousTypeId);
        };
    }
}

bool CppSyntaxParser::parseDeclaration(DeclarationInfo &result)
{
    TokenCursor::Checkpoint checkpoint = mCursor.checkpoint();
    SourcePosition start = mCursor.current().position;
    result = DeclarationInfo();
    result.fileName = mCursor.current().fileName;
    const CppKeyword kw = mCursor.current().keyword;
    const CppKeyword peekKw = mCursor.peek().keyword;
    if (kw == CppKeyword::Extern && peekKw == CppKeyword::Template) {
        result.specifiers.properties.setFlag(DeclSpecifierProperty::Extern);
        mCursor.advance();
        mCursor.advance();
    } else if (!mDeclarationParser.parseTemplatePrefix(result)) {
        mCursor.restore(checkpoint);
        result = DeclarationInfo();
        return false;
    }
    if (kw == CppKeyword::Inline && peekKw == CppKeyword::Namespace) {
        result.specifiers.properties.setFlag(DeclSpecifierProperty::Inline);
        mCursor.advance();
    }
    if (kw == CppKeyword::Typedef
            && (peekKw == CppKeyword::Class || peekKw == CppKeyword::Struct
                || peekKw == CppKeyword::Union || peekKw == CppKeyword::Enum)) {
        result.specifiers.properties.setFlag(DeclSpecifierProperty::Typedef);
        mCursor.advance();
    }
    const CppKeyword bodyKw = mCursor.current().keyword;
    bool classKey = bodyKw == CppKeyword::Class || bodyKw == CppKeyword::Struct
            || bodyKw == CppKeyword::Union;
    bool classDefinitionOrForwardDeclaration = result.specifiers.properties.testFlag(
                DeclSpecifierProperty::Typedef);
    if (classKey && !classDefinitionOrForwardDeclaration) {
        TokenCursor::Checkpoint classStart = mCursor.checkpoint();
        mCursor.advance();
        mDeclarationParser.parseQualifiedNameText();
        bool finalSpecifier = mCursor.consume("final");
        classDefinitionOrForwardDeclaration = mCursor.currentText() == QLatin1String("{")
                || mCursor.currentText() == QLatin1String(":")
                || (!finalSpecifier && mCursor.currentText() == QLatin1String(";"));
        mCursor.restore(classStart);
    }
    bool success = false;
    if (bodyKw == CppKeyword::Namespace)
        success = parseNamespace(result);
    else if (classKey && classDefinitionOrForwardDeclaration)
        success = parseClass(result);
    else if (bodyKw == CppKeyword::Enum)
        success = parseEnum(result);
    else if (bodyKw == CppKeyword::Using)
        success = parseUsing(result);
    else {
        success = mDeclarationParser.parseSimpleDeclaration(result);
        if (success) {
            const bool functionDecl = !result.declarators.isEmpty()
                    && !result.declarators.first().derivations.isEmpty()
                    && result.declarators.first().derivations.first().kind == TypeDerivationKind::Function;
            if (functionDecl && mCursor.currentText() == QLatin1String("{")
                    && mCursor.peek(-1).text != QLatin1String(";")) {
                parseBlock(result);
            }
        }
    }
    if (success) {
        if (result.templateKind == TemplateDeclarationKind::Primary) {
            for (const DeclaratorInfo &declarator : result.declarators) {
                if (declarator.name.contains('<') && declarator.name.endsWith('>')) {
                    result.templateKind = TemplateDeclarationKind::PartialSpecialization;
                    break;
                }
            }
        }
        result.range.start = start;
        const bool isFunctionBody = result.bodyRange.isValid()
                && result.kind == DeclarationKind::Simple;
        result.range.end = isFunctionBody
                ? result.bodyRange.end : mCursor.peek(-1).position;
    } else {
        mCursor.restore(checkpoint);
        result = DeclarationInfo();
    }
    return success;
}

bool CppSyntaxParser::parseClass(DeclarationInfo &result)
{
    result.typeStart = mCursor.current().position;
    QString keyword = mCursor.currentText().toString();
    mCursor.advance();
    result.kind = DeclarationKind::Class;
    if (keyword == QLatin1String("class"))
        result.classKey = ClassKey::Class;
    else if (keyword == QLatin1String("struct"))
        result.classKey = ClassKey::Struct;
    else
        result.classKey = ClassKey::Union;

    DeclaratorInfo declarator;
    TokenCursor::Checkpoint nameStart = mCursor.checkpoint();
    declarator.name = mDeclarationParser.parseQualifiedNameText();
    TokenCursor::Checkpoint nameEnd = mCursor.checkpoint();
    declarator.position = mCursor.current().position;
    mDeclarationParser.parseTemplatePattern(declarator, nameStart, nameEnd);
    result.declarators.append(declarator);
    result.specifiers.properties.setFlag(DeclSpecifierProperty::Final, mCursor.consume("final"));
    if (mCursor.consume(":"))
        result.baseClasses = readBaseClasses();
    if (mCursor.consume(";"))
        return true;
    SourcePosition bodyStart = mCursor.current().position;
    if (mCursor.currentText() != QLatin1String("{")) {
        if (!result.specifiers.properties.testFlag(DeclSpecifierProperty::Typedef)
                || !parseTrailingDeclarators(result)) {
            return false;
        }
        mCursor.consume(";");
        return true;
    }
    int closeIndex = matchedScopeClose(mCursor);
    mCursor.advance();

    int checkpoint = mDeclarationParser.templateParameterCheckpoint();
    mDeclarationParser.appendTemplateParameters(result.templateParameters);
    struct TemplateParameterScope {
        CppDeclarationParser *parser;
        int checkpoint;
        ~TemplateParameterScope() { parser->restoreTemplateParameters(checkpoint); }
    } templateParameterScope{&mDeclarationParser, checkpoint};
    QString previousClassName = mDeclarationParser.currentClassName();
    mDeclarationParser.setCurrentClassName(declarator.name);
    DeclarationAccessibility accessibility = result.classKey == ClassKey::Class
            ? DeclarationAccessibility::Private : DeclarationAccessibility::Public;
    while (!mCursor.atEnd()
           && (closeIndex >= 0 ? mCursor.index() < closeIndex : mCursor.currentText() != QLatin1String("}"))) {
        ScopeRecovery recovery(mCursor, closeIndex, mRootFileName, "class");
        if (mCursor.current().kind == CppTokenizer::TokenKind::Preprocessor
                || mCursor.current().kind == CppTokenizer::TokenKind::FileBoundary) {
            mCursor.advance();
            continue;
        }
        if (mCursor.consume(";"))
            continue;
        DeclarationAccessibility declaredAccessibility = DeclarationAccessibility::Default;
        if (mCursor.currentText() == QLatin1String("public") || mCursor.currentText() == QLatin1String("protected")
                || mCursor.currentText() == QLatin1String("private")) {
            const QStringView text = mCursor.currentText();
            if (mCursor.peek().text == QLatin1String(":")) {
                if (text == QLatin1String("public"))
                    accessibility = DeclarationAccessibility::Public;
                else if (text == QLatin1String("protected"))
                    accessibility = DeclarationAccessibility::Protected;
                else
                    accessibility = DeclarationAccessibility::Private;
                mCursor.advance();
                mCursor.advance();
                continue;
            }
            declaredAccessibility = accessibility;
        }
        DeclarationInfo child;
        if (!parseDeclaration(child)) {
            skipDeclaration();
            continue;
        }
        if (child.accessibility == DeclarationAccessibility::Default)
            child.accessibility = declaredAccessibility == DeclarationAccessibility::Default
                    ? accessibility : declaredAccessibility;
        result.children.append(child);
        if (mCursor.currentText() == QLatin1String("{"))
            skipBalanced();
        mCursor.consume(";");
    }
    if (closeIndex >= 0) {
        Q_ASSERT(mCursor.index() == closeIndex);
        Q_ASSERT(mCursor.currentText() == QLatin1String("}"));
    }
    SourcePosition bodyEnd = mCursor.currentText() == QLatin1String("}")
            ? mCursor.current().position : mCursor.peek(-1).position;
    result.bodyRange = SourceRange{bodyStart, bodyEnd};
    mCursor.consume("}");
    if (!parseTrailingDeclarators(result)) {
        mDeclarationParser.setCurrentClassName(previousClassName);
        return false;
    }
    nameAnonymousType(result);
    mDeclarationParser.setCurrentClassName(previousClassName);
    mCursor.consume(";");
    return true;
}

bool CppSyntaxParser::parseTrailingDeclarators(DeclarationInfo &result)
{
    if (mCursor.atEnd() || mCursor.currentText() == QLatin1String(";") || mCursor.currentText() == QLatin1String("}"))
        return true;
    return mDeclarationParser.parseInitDeclaratorList(result);
}

void CppSyntaxParser::nameAnonymousType(DeclarationInfo &declaration)
{
    if (!declaration.declarators.isEmpty()
            && declaration.declarators.first().name.isEmpty()
            && declaration.bodyRange.isValid()) {
        if (declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Typedef)
                && declaration.declarators.count() > 1) {
            declaration.declarators[0].name =
                    "__RED_PANDA_IDE__" + declaration.declarators[1].name;
        } else {
            declaration.declarators[0].name = mAnonymousTypeNameGenerator();
        }
    }
}

bool CppSyntaxParser::parseNamespace(DeclarationInfo &result)
{
    result.kind = DeclarationKind::Namespace;
    mCursor.advance();
    DeclaratorInfo declarator;
    declarator.name = mDeclarationParser.parseQualifiedNameText();
    declarator.position = mCursor.current().position;
    result.declarators.append(declarator);

    if (mCursor.consume("=")) {
        result.kind = DeclarationKind::NamespaceAlias;
        result.specifiers.type.qualifiedName = mDeclarationParser.parseQualifiedNameText();
        mCursor.consume(";");
        return true;
    }
    SourcePosition bodyStart = mCursor.current().position;
    if (mCursor.currentText() != QLatin1String("{"))
        return false;
    int closeIndex = matchedScopeClose(mCursor);
    mCursor.advance();
    while (!mCursor.atEnd()
           && (closeIndex >= 0 ? mCursor.index() < closeIndex : mCursor.currentText() != QLatin1String("}"))) {
        ScopeRecovery recovery(mCursor, closeIndex, mRootFileName, "namespace");
        if (mCursor.current().kind == CppTokenizer::TokenKind::Preprocessor
                || mCursor.current().kind == CppTokenizer::TokenKind::FileBoundary) {
            mCursor.advance();
            continue;
        }
        if (mCursor.consume(";"))
            continue;
        DeclarationInfo child;
        if (!parseDeclaration(child)) {
            skipDeclaration();
            continue;
        }
        result.children.append(child);
        if (mCursor.currentText() == QLatin1String("{"))
            skipBalanced();
        mCursor.consume(";");
    }
    if (closeIndex >= 0) {
        Q_ASSERT(mCursor.index() == closeIndex);
        Q_ASSERT(mCursor.currentText() == QLatin1String("}"));
    }
    SourcePosition bodyEnd = mCursor.currentText() == QLatin1String("}")
            ? mCursor.current().position : mCursor.peek(-1).position;
    result.bodyRange = SourceRange{bodyStart, bodyEnd};
    mCursor.consume("}");
    mCursor.consume(";");
    return true;
}

bool CppSyntaxParser::parseEnum(DeclarationInfo &result)
{
    result.typeStart = mCursor.current().position;
    result.kind = DeclarationKind::Enum;
    mCursor.advance();
    if (mCursor.currentText() == QLatin1String("class") || mCursor.currentText() == QLatin1String("struct")) {
        result.enumScoped = true;
        mCursor.advance();
    }
    DeclaratorInfo declarator;
    declarator.name = mDeclarationParser.parseQualifiedNameText();
    declarator.position = mCursor.current().position;
    result.declarators.append(declarator);
    if (mCursor.consume(":"))
        mDeclarationParser.parseDeclSpecifierSeq(result.specifiers);
    if (mCursor.consume(";"))
        return true;
    SourcePosition bodyStart = mCursor.current().position;
    if (mCursor.currentText() != QLatin1String("{")) {
        if (!result.specifiers.properties.testFlag(DeclSpecifierProperty::Typedef)
                || !parseTrailingDeclarators(result)) {
            return false;
        }
        mCursor.consume(";");
        return true;
    }
    mCursor.advance();

    while (!mCursor.atEnd() && mCursor.currentText() != QLatin1String("}")) {
        EnumeratorInfo enumerator;
        enumerator.name = mCursor.currentText().toString();
        enumerator.range.start = mCursor.current().position;
        mCursor.advance();
        if (mCursor.consume("="))
            enumerator.value = readUntil({",", "}"});
        enumerator.range.end = mCursor.peek(-1).position;
        result.enumerators.append(enumerator);
        if (mCursor.consume(","))
            continue;
        if (mCursor.currentText() != QLatin1String("}"))
            skipDeclaration();
    }
    SourcePosition bodyEnd = mCursor.currentText() == QLatin1String("}")
            ? mCursor.current().position : mCursor.peek(-1).position;
    result.bodyRange = SourceRange{bodyStart, bodyEnd};
    mCursor.consume("}");
    if (!parseTrailingDeclarators(result))
        return false;
    nameAnonymousType(result);
    mCursor.consume(";");
    return true;
}

bool CppSyntaxParser::parseUsing(DeclarationInfo &result)
{
    mCursor.advance();
    if (mCursor.consume("namespace")) {
        result.kind = DeclarationKind::Using;
        result.usingKind = UsingDeclarationKind::Namespace;
        DeclaratorInfo declarator;
        declarator.name = mDeclarationParser.parseQualifiedNameText();
        result.declarators.append(declarator);
        mCursor.consume(";");
        return true;
    }
    if (mCursor.consume("enum")) {
        result.kind = DeclarationKind::Using;
        result.usingKind = UsingDeclarationKind::Enum;
        DeclaratorInfo declarator;
        declarator.name = mDeclarationParser.parseQualifiedNameText();
        result.declarators.append(declarator);
        mCursor.consume(";");
        return true;
    }

    DeclaratorInfo declarator;
    declarator.name = mDeclarationParser.parseQualifiedNameText();
    declarator.position = mCursor.current().position;
    result.declarators.append(declarator);
    if (!mCursor.consume("=")) {
        result.kind = DeclarationKind::Using;
        mCursor.consume(";");
        return true;
    }

    result.kind = DeclarationKind::Alias;
    if (!mDeclarationParser.parseDeclSpecifierSeq(result.specifiers))
        return false;
    DeclaratorInfo targetDeclarator;
    if (!mDeclarationParser.parseDeclarator(targetDeclarator))
        return false;
    result.specifiers.type.derivations += targetDeclarator.derivations;
    mCursor.consume(";");
    return true;
}

void CppSyntaxParser::skipUntil(const QSet<QString> &delimiters)
{
    while (!mCursor.atEnd() && mCursor.current().kind != CppTokenizer::TokenKind::FileBoundary
           && mCursor.currentText() != QLatin1String("}")
           && !delimiters.contains(mCursor.currentText().toString())) {
        if (mCursor.current().matchingBracketIndex > mCursor.index())
            skipBalanced();
        else
            mCursor.advance();
    }
}

QString CppSyntaxParser::readUntil(const QSet<QString> &delimiters)
{
    QString result;
    while (!mCursor.atEnd() && mCursor.current().kind != CppTokenizer::TokenKind::FileBoundary
           && mCursor.currentText() != QLatin1String("}")
           && !delimiters.contains(mCursor.currentText().toString())) {
        const QStringView text = mCursor.currentText();
        if (mCursor.current().matchingBracketIndex > mCursor.index())
            result += readBalanced(mCursor);
        else {
            appendToken(result, text);
            mCursor.advance();
        }
    }
    return result;
}

QStringList CppSyntaxParser::readBaseClasses()
{
    QStringList result;
    QString currentBase;
    int angleLevel = 0;
    while (!mCursor.atEnd()
           && mCursor.currentText() != QLatin1String("{")
           && mCursor.currentText() != QLatin1String(";")) {
        const QStringView text = mCursor.currentText();
        if (text == QLatin1String(",") && angleLevel == 0) {
            result.append(currentBase.trimmed());
            currentBase.clear();
            mCursor.advance();
            continue;
        }
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            appendToken(currentBase, readBalanced(mCursor));
            continue;
        }
        if (text == QLatin1String("<"))
            ++angleLevel;
        else if (text == QLatin1String(">"))
            --angleLevel;
        else if (text == QLatin1String(">>"))
            angleLevel = qMax(0, angleLevel - 2);
        appendToken(currentBase, text);
        mCursor.advance();
    }
    if (!currentBase.trimmed().isEmpty())
        result.append(currentBase.trimmed());
    return result;
}

void CppSyntaxParser::skipBalanced()
{
    mCursor.skipToMatch();
    if (!mCursor.atEnd()
            && mCursor.current().kind != CppTokenizer::TokenKind::FileBoundary)
        mCursor.advance();
}

void CppSyntaxParser::skipDeclaration()
{
    while (!mCursor.atEnd()) {
        const QStringView text = mCursor.currentText();
        if (text == QLatin1String(";") || text == QLatin1String("}"))
            return;
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            skipBalanced();
            if (text == QLatin1String("{"))
                return;
        } else {
            mCursor.advance();
        }
    }
}


bool CppSyntaxParser::parseBlock(DeclarationInfo &result)
{
    if (mCursor.currentText() != QLatin1String("{"))
        return false;
    if (!result.range.start.isValid())
        result.range.start = mCursor.current().position;
    result.bodyRange.start = mCursor.current().position;
    int closeIndex = matchedScopeClose(mCursor);
    mCursor.advance();
    while (!mCursor.atEnd()
           && (closeIndex >= 0 ? mCursor.index() < closeIndex : mCursor.currentText() != QLatin1String("}"))) {
        ScopeRecovery recovery(mCursor, closeIndex, mRootFileName, "block");
        if (mCursor.current().kind == CppTokenizer::TokenKind::Preprocessor
                || mCursor.current().kind == CppTokenizer::TokenKind::FileBoundary) {
            mCursor.advance();
            continue;
        }
        if (mCursor.consume(";"))
            continue;
        DeclarationInfo child;
        if (mCursor.currentText() == QLatin1String("for")) {
            if (!parseFor(child))
                skipDeclaration();
            else
                result.children.append(child);
            continue;
        }
        if (mCursor.currentText() == QLatin1String("try")) {
            mCursor.advance();
            child.kind = DeclarationKind::Block;
            if (mCursor.currentText() == QLatin1String("{"))
                parseBlock(child);
            else
                skipDeclaration();
            result.children.append(child);
            continue;
        }
        if (mCursor.currentText() == QLatin1String("catch")) {
            if (!parseCatch(child))
                skipDeclaration();
            else
                result.children.append(child);
            continue;
        }
        if (mCursor.currentText() == QLatin1String("while") || mCursor.currentText() == QLatin1String("if")
                || mCursor.currentText() == QLatin1String("switch")) {
            if (!parseControlBlock(child))
                skipDeclaration();
            else
                result.children.append(child);
            continue;
        }
        if (mCursor.currentText() == QLatin1String("{")) {
            child.kind = DeclarationKind::Block;
            if (!parseBlock(child))
                skipBalanced();
            else
                result.children.append(child);
            continue;
        }
        if (mCursor.current().kind == CppTokenizer::TokenKind::Identifier
                && mCursor.peek().text == QLatin1String(":")
                && mCursor.currentText() != QLatin1String("default")
                && mCursor.peek(-1).text != QLatin1String("case")
                && mCursor.peek(-1).text != QLatin1String("?")) {
            child.kind = DeclarationKind::Label;
            child.range.start = mCursor.current().position;
            DeclaratorInfo label;
            label.name = mCursor.currentText().toString();
            label.position = mCursor.current().position;
            child.declarators.append(label);
            mCursor.advance();
            mCursor.advance();
            child.range.end = mCursor.peek(-1).position;
            result.children.append(child);
            continue;
        }
        TokenCursor::Checkpoint checkpoint = mCursor.checkpoint();
        if (parseDeclaration(child)) {
            result.children.append(child);
            continue;
        }
        mCursor.restore(checkpoint);
        child.kind = DeclarationKind::Expression;
        mDeclarationParser.parseExpression(child, {";", "}"});
        result.children.append(child);
        mCursor.consume(";");
    }
    if (closeIndex >= 0) {
        Q_ASSERT(mCursor.index() == closeIndex);
        Q_ASSERT(mCursor.currentText() == QLatin1String("}"));
    }
    result.bodyRange.end = mCursor.currentText() == QLatin1String("}")
            ? mCursor.current().position : mCursor.peek(-1).position;
    mCursor.consume("}");
    result.range.end = mCursor.peek(-1).position;
    return true;
}

bool CppSyntaxParser::parseFor(DeclarationInfo &result)
{
    result.kind = DeclarationKind::Block;
    result.range.start = mCursor.current().position;
    mCursor.advance();
    if (!mCursor.consume("("))
        return false;

    TokenCursor::Checkpoint declarationStart = mCursor.checkpoint();
    DeclaratorInfo loopVariable;
    bool firstLoopHeaderOk = false;
    if (mDeclarationParser.parseDeclSpecifierSeq(result.specifiers)) {
        if (mDeclarationParser.atStructuredBindingList()) {
            DeclarationInfo sb;
            if (mDeclarationParser.parseStructuredBinding(sb)) {
                result.declarators = sb.declarators;
                result.structuredBinding = sb.structuredBinding;
                firstLoopHeaderOk = true;
            }
        } else if (mDeclarationParser.parseDeclarator(loopVariable)) {
            result.declarators.append(loopVariable);
            firstLoopHeaderOk = true;
        }
    }
    if (firstLoopHeaderOk && mCursor.consume(":")) {
        TokenCursor::Checkpoint expressionStart = mCursor.checkpoint();
        result.rangeExpressionPosition = mCursor.current().position;
        skipUntil({")"});
        result.rangeExpressionTokens = {expressionStart.index, mCursor.index()};
        mCursor.consume(")");
        return parseStatementBody(result);
    }

    mCursor.restore(declarationStart);
    DeclarationInfo initializer;
    TokenCursor::Checkpoint initializerStart = mCursor.checkpoint();
    if (parseDeclaration(initializer)) {
        result.children.append(initializer);
    } else {
        mCursor.restore(initializerStart);
        skipUntil({";"});
        mCursor.consume(";");
    }

    TokenCursor::Checkpoint rangeStart = mCursor.checkpoint();
    DeclSpecifierInfo rangeSpecifiers;
    DeclaratorInfo rangeVariable;
    bool secondLoopHeaderOk = false;
    if (mDeclarationParser.parseDeclSpecifierSeq(rangeSpecifiers)) {
        if (mDeclarationParser.atStructuredBindingList()) {
            DeclarationInfo sb;
            if (mDeclarationParser.parseStructuredBinding(sb)) {
                result.specifiers = rangeSpecifiers;
                result.declarators = sb.declarators;
                result.structuredBinding = sb.structuredBinding;
                secondLoopHeaderOk = true;
            }
        } else if (mDeclarationParser.parseDeclarator(rangeVariable)) {
            result.specifiers = rangeSpecifiers;
            result.declarators.append(rangeVariable);
            secondLoopHeaderOk = true;
        }
    }
    if (secondLoopHeaderOk && mCursor.consume(":")) {
        TokenCursor::Checkpoint expressionStart = mCursor.checkpoint();
        result.rangeExpressionPosition = mCursor.current().position;
        skipUntil({")"});
        result.rangeExpressionTokens = {expressionStart.index, mCursor.index()};
        mCursor.consume(")");
        return parseStatementBody(result);
    }
    mCursor.restore(rangeStart);
    skipUntil({";"});
    mCursor.consume(";");
    skipUntil({")"});
    mCursor.consume(")");
    return parseStatementBody(result);
}

bool CppSyntaxParser::parseCatch(DeclarationInfo &result)
{
    result.kind = DeclarationKind::Block;
    result.range.start = mCursor.current().position;
    mCursor.advance();
    if (!mCursor.consume("("))
        return false;
    if (mCursor.currentText() == QLatin1String("...")) {
        mCursor.advance();
    } else {
        DeclarationInfo exception;
        TokenCursor::Checkpoint exceptionStart = mCursor.checkpoint();
        if (parseDeclaration(exception))
            result.children.append(exception);
        else
            mCursor.restore(exceptionStart);
    }
    if (mCursor.currentText() != QLatin1String(")"))
        skipUntil({")"});
    mCursor.consume(")");
    return parseStatementBody(result);
}

bool CppSyntaxParser::parseControlBlock(DeclarationInfo &result)
{
    result.kind = DeclarationKind::Block;
    result.range.start = mCursor.current().position;
    const bool isIf = mCursor.currentText() == QLatin1String("if");
    mCursor.advance();
    if (isIf)
        mCursor.consume("constexpr");
    if (mCursor.consume("(")) {
        TokenCursor::Checkpoint conditionStart = mCursor.checkpoint();
        DeclarationInfo conditionDeclaration;
        if (parseDeclaration(conditionDeclaration)) {
            result.children.append(conditionDeclaration);
            mCursor.consume(";");
            if (mCursor.currentText() != QLatin1String(")"))
                skipUntil({")"});
            mCursor.consume(")");
        } else {
            mCursor.restore(conditionStart);
            skipUntil({")"});
            mCursor.consume(")");
        }
    }
    if (!parseStatementBody(result))
        return false;
    if (isIf && mCursor.currentText() == QLatin1String("else")
            && mCursor.peek(1).keyword != CppKeyword::If) {
        mCursor.advance();
        if (mCursor.currentText() == QLatin1String("{")) {
            DeclarationInfo elseBlock;
            elseBlock.kind = DeclarationKind::Block;
            elseBlock.range.start = mCursor.current().position;
            if (!parseStatementBody(elseBlock))
                return false;
            result.range.end = elseBlock.range.end;
            result.children.append(std::move(elseBlock));
        } else {
            if (mCursor.atEnd() || mCursor.currentText() == QLatin1String("}"))
                return false;
            DeclarationInfo exprChild;
            mDeclarationParser.parseExpression(exprChild, {";", "}"});
            mCursor.consume(";");
            result.range.end = mCursor.peek(-1).position;
            result.children.append(std::move(exprChild));
        }
    }
    return true;
}

bool CppSyntaxParser::parseStatementBody(DeclarationInfo &result)
{
    if (mCursor.currentText() == QLatin1String("{"))
        return parseBlock(result);
    if (mCursor.atEnd() || mCursor.currentText() == QLatin1String("}"))
        return false;
    skipDeclaration();
    mCursor.consume(";");
    result.range.end = mCursor.peek(-1).position;
    return true;
}
