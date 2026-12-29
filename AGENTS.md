# EV3 plotter

This repository uses C++17 and Catch2 v2. Build and test Linux changes under WSL with CMake, Ninja and CTest.

## C++ initialization

Prefer direct brace initialization wherever possible, including for members, constants, local variables, references and structured bindings. For example, use `int value{42};` and `const auto result{calculate()};`.

Preserve semantics. Use another form when braces would change overload resolution, select an unintended initializer-list constructor, or change type deduction.
