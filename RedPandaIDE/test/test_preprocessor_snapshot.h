#ifndef TEST_PREPROCESSOR_SNAPSHOT_H
#define TEST_PREPROCESSOR_SNAPSHOT_H

#include <QHash>
#include <QObject>
#include <QStringList>

#include "preprocessor_snapshot.h"

class TestPreprocessorSnapshot : public QObject
{
    Q_OBJECT
private slots:
    void test_simple_code_handwritten();
    void test_whitespace_and_bol();
    void test_boundaries_and_positions();
    void test_match_indices_and_unmatched();
    void test_literals_and_operators();
    void test_attribute_and_extension_filtering();
    void test_preprocessor_tokens();
    void test_sequence_queries();
    void test_unified_and_reference_equivalence();
    void test_compare_detects_mutations();
    void test_unified_contract_view();
    void test_from_unified_batch_layout();

private:
    QString mLastRootPath;
    static PreprocessorTest::PreprocessSnapshot snapshotFromSourceLines(
            const QStringList &lines, bool skipExtensions = false);
    PreprocessorTest::PreprocessSnapshot snapshotFromVirtualFiles(
            const QHash<QString, QStringList> &files, const QString &root);
};

#endif // TEST_PREPROCESSOR_SNAPSHOT_H
