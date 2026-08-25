#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

static std::string Refactor(const int Number, const std::string& Name)
{
    const auto Input = std::filesystem::path(TEST_DATA_PATH) / ("test" + std::to_string(Number) + ".cpp");
    const auto Temp = std::filesystem::temp_directory_path() / (Name + ".cpp");

    std::filesystem::copy_file(Input, Temp, std::filesystem::copy_options::overwrite_existing);

    const std::string Command = "\"" REFACTOR_TOOL_PATH "\" \"" + Temp.string() + "\" -- -std=c++17";
    EXPECT_EQ(std::system(Command.c_str()), 0);

    std::ifstream File(Temp);

    const std::string Result((std::istreambuf_iterator<char>(File)), std::istreambuf_iterator<char>());

    std::filesystem::remove(Temp);

    return Result;
}

TEST(VirtualDestructor, Test1)
{
    EXPECT_NE(Refactor(1, "Test1").find("virtual ~BaseNonVirtual()"), std::string::npos);
}

TEST(VirtualDestructor, Test2)
{
    EXPECT_EQ(Refactor(1, "Test2").find("virtual ~Standalone()"), std::string::npos);
}

TEST(Override, Test3)
{
    EXPECT_NE(Refactor(2, "Test3").find("void func(int a) override"), std::string::npos);
}

TEST(Override, Test4)
{
    EXPECT_EQ(Refactor(2, "Test4").find("override override"), std::string::npos);
}

TEST(RangeFor, Test5)
{
    EXPECT_NE(Refactor(3, "Test5").find("const CustomType& x"), std::string::npos);
}

TEST(RangeFor, Test6)
{
    EXPECT_EQ(Refactor(3, "Test6").find("const int& x"), std::string::npos);
}