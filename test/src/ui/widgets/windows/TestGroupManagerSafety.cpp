#include <catch2/catch_test_macros.hpp>
#include <QTemporaryDir>

#include "ui/widgets/windows/GroupManagerSafety.hpp"

using namespace Qv2ray::ui::group_manager_safety;

TEST_CASE("group membership removal distinguishes unlink from persisted deletion")
{
    REQUIRE_FALSE(RemovesLastMembership(3, 2));
    REQUIRE(RemovesLastMembership(2, 2));
    REQUIRE(RemovesLastMembership(1, 1));
    REQUIRE(RemovesLastMembership(0, 1));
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
