#include "Test.h"

#include <exception>

int main()
{
    int failed = 0;
    for (const auto& test : test::registry())
    {
        try
        {
            test.body();
            std::cout << "[ PASS ] " << test.name << '\n';
        }
        catch (const test::Failure& failure)
        {
            ++failed;
            std::cout << "[ FAIL ] " << test.name << "\n         " << failure.message << '\n';
        }
        catch (const std::exception& error)
        {
            ++failed;
            std::cout << "[ FAIL ] " << test.name << "\n         exception: " << error.what() << '\n';
        }
    }
    std::cout << test::registry().size() - failed << '/' << test::registry().size() << " tests passed\n";
    return failed == 0 ? 0 : 1;
}
