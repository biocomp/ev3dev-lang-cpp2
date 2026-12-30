# EV3 plotter

This repository uses C++17 and Catch2 v2. Build and test Linux changes under WSL with CMake, Ninja and CTest.

## C++ initialization

Prefer direct brace initialization wherever possible, including for members, constants, local variables, references and structured bindings. For example, use `int value{42};` and `const auto result{calculate()};`.

Preserve semantics. Use another form when braces would change overload resolution, select an unintended initializer-list constructor, or change type deduction.

In C++ classes, follow this definition pattern:
MyClassOrStruct{
  public:
    definition
    methods
    data

  proteted:
    definition
    methods
    data

  private:
    definition
    methods
    data
};

## Control flow

Use braces and multiline bodies for control statements. Leave one blank line after a completed control statement when another statement follows in the same block. Keep else, else if, catch and the trailing while of a do-while loop attached. Omit the blank line before a closing brace.

## Leading comments

Leave one blank line before a standalone comment or comment block that describes the following statement, declaration, definition, or group of lines. Keep the comment directly adjacent to the code it describes. Apply this to line, block, and documentation comments. Keep consecutive lines of the same comment together.
