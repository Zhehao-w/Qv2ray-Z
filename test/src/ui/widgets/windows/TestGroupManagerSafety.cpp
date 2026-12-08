#include <catch2/catch_test_macros.hpp>
#include <QTemporaryDir>

#include "ui/widgets/windows/GroupManagerSafety.hpp"

using namespace Qv2ray::ui::group_manager_safety;

TEST_CASE("group membership removal distinguishes unlink from persisted deletion")
{
    REQUIRE(ClassifyConnectionRemoval(3) == ConnectionRemovalEffect::UnlinkOnly);
    REQUIRE(ClassifyConnectionRemoval(2) == ConnectionRemovalEffect::UnlinkOnly);
    REQUIRE(ClassifyConnectionRemoval(1) == ConnectionRemovalEffect::DeletePersistedConnection);

    // An inconsistent zero-membership observation must fail toward the safer,
    // destructive classification rather than silently bypass confirmation.
    REQUIRE(ClassifyConnectionRemoval(0) == ConnectionRemovalEffect::DeletePersistedConnection);
}

TEST_CASE("bulk removal asks before any batch containing persisted deletion")
{
    REQUIRE_FALSE(RequiresDestructiveRemovalConfirmation(0));
    REQUIRE(RequiresDestructiveRemovalConfirmation(1));
    REQUIRE(RequiresDestructiveRemovalConfirmation(4));
}

TEST_CASE("Group export saves duplicate names without replacing an existing file")
{
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const QDir base(directory.path());
    REQUIRE(StringToFile("previous", base.filePath("Tokyo_1.json")));
    REQUIRE(WriteNewConnectionExport(base, "Tokyo/1", "first"));
    REQUIRE(WriteNewConnectionExport(base, "Tokyo:1", "second"));
    REQUIRE(StringFromFile(base.filePath("Tokyo_1.json")) == "previous");
    REQUIRE(StringFromFile(base.filePath("Tokyo_1 (2).json")) == "first");
    REQUIRE(StringFromFile(base.filePath("Tokyo_1 (3).json")) == "second");
}
