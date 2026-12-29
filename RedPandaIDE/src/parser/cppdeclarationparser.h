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
#ifndef CPPDECLARATIONPARSER_H
#define CPPDECLARATIONPARSER_H

#include <initializer_list>
#include <QSet>
#include <functional>
#include "preprocessedtoken.h"
#include "cpptypes.h"

using SyntheticNameGenerator = std::function<QString()>;
template <typename T> class QStringViewHashMap;

struct LambdaInfo {
    QString command;
    SourceRange range;
    SourceRange parameterRange; // Parameter list (..); invalid when the lambda omits (..).
    QVector<ParameterInfo> parameters;
    TypeInfo returnType;
    bool hasTrailingReturnType = false;
    bool isMutable = false;
    NoexceptKind noexceptKind = NoexceptKind::None;
    QString noexceptExpression;
    CppTokenizer::TokenList returnExpression;
    std::shared_ptr<DeclarationInfo> body;
};

class CppDeclarationParser
{
public:
    explicit CppDeclarationParser(TokenCursor &cursor,
                                  const CppParsingOptions &options = {},
                                  SyntheticNameGenerator syntheticNameGenerator = {},
                                  QStringViewHashMap<QString> *stringPool = nullptr);

    bool parseDeclaration(DeclarationInfo &result);
    bool parseSimpleDeclaration(DeclarationInfo &result);
    void parseExpression(DeclarationInfo &result, std::initializer_list<const char *> delimiters);
    bool parseTemplatePrefix(DeclarationInfo &result);
    bool parseDeclSpecifierSeq(DeclSpecifierInfo &result, bool allowConstructor = false);
    bool parseDeclarator(DeclaratorInfo &result);
    bool parseStructuredBinding(DeclarationInfo &result);
    bool atStructuredBindingList() const;
    bool parseInitDeclaratorList(DeclarationInfo &result);
    bool parseFunctionSuffix(TypeDerivation &function);
    bool parseParameter(ParameterInfo &result);
    bool parseTemplateArguments(TypeInfo &result);
    bool parseTemplatePattern(DeclaratorInfo &result, const TokenCursor::Checkpoint &nameStart,
                              const TokenCursor::Checkpoint &nameEnd);
    QString parseQualifiedNameText();
    void setCurrentClassName(const QString &className);
    const QString &currentClassName() const { return mClassName; }
    int templateParameterCheckpoint() const { return mTemplateParameters.count(); }
    void appendTemplateParameters(const QVector<TemplateParameterInfo> &parameters);
    void restoreTemplateParameters(int checkpoint);

private:
    bool parseTypeName(TypeInfo &result);
    bool skipTemplateArguments();
    bool isConstructorDeclaration();
    QString parseOperatorName();
    QString readBalancedToken(const char *opening, const char *closing, bool buildText = true);
    QString readConsumedText(const TokenCursor::Checkpoint &start);
    QString normalizeParameterText(const TokenCursor::Checkpoint &start,
                                   const TokenCursor::Checkpoint &end,
                                   const SourcePosition &namePosition,
                                   bool &changed);
    QString normalizedTemplateParameter(QStringView name) const;
    void skipBalancedToken();
    bool parseLambda(LambdaInfo &result);
    QString readUntilDelimiter(std::initializer_list<const char *> delimiters, DeclaratorInfo *declarator);
    void skipExpression(std::initializer_list<const char *> delimiters, DeclaratorInfo *declarator);
    void skipTemplateRequiresClause();
    void skipRequiresClause();
    void skipTemplateDefaultArgument(bool nonType = false);
    void readNoexcept(NoexceptKind &kind, QString &expression);
    void applyTrailingReturn(TypeDerivation &function);
    bool isBuiltinType(QStringView text) const;
    bool isDeclarationDelimiter(QStringView text) const;
    bool consumePointerQualifier(TypeDerivation &derivation);

    struct TemplateParameterEntry {
        QString original;
        QString encoded;
    };

    QString internText(QStringView text) const;

    TokenCursor &mCursor;
    QString mClassName;
    QVector<TemplateParameterEntry> mTemplateParameters;
    SyntheticNameGenerator mSyntheticNameGenerator;
    int mSyntheticId = 0;
    CppParsingOptions mOptions;
    QStringViewHashMap<QString> *mStringPool = nullptr;
};

#endif // CPPDECLARATIONPARSER_H
