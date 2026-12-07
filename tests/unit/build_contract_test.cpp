#include <gtest/gtest.h>
#include <fincore/version.hpp>

TEST(BuildContract, PublishesSemanticVersion) {
    EXPECT_EQ(fincore::version_major, 0);
    EXPECT_EQ(fincore::version_minor, 5);
    EXPECT_EQ(fincore::version_patch, 2);
    EXPECT_STREQ(fincore::version_string, "0.5.2");
    EXPECT_EQ(fincore::version(), "0.5.2");
}
