# array

`array<T>` is a list of values of one type `T`, such as `array<int>` or `array<string>`. `int[]` is another way to write `array<int>`. Indices and counts are `int`, and the first element has index 0. Part of the [Zodiac reference](index.md).

## Contents

- [About arrays](#about-arrays)
  - [class array](#class-array)
  - [array factories](#array-factories)
  - [array initializer list](#array-initializer-list)
- [Reading and changing elements](#reading-and-changing-elements)
  - [array indexing](#array-indexing)
  - [array assignment](#array-assignment)
  - [array comparison](#array-comparison)
  - [array foreach loop](#array-foreach-loop)
  - [array.length](#arraylength)
  - [array.empty](#arrayempty)
- [Growing and shrinking an array](#growing-and-shrinking-an-array)
  - [array.resize](#arrayresize)
  - [array.reserve](#arrayreserve)
  - [array.clear](#arrayclear)
  - [array.insert_at](#arrayinsert_at)
  - [array.insert_last](#arrayinsert_last)
  - [array.remove_at](#arrayremove_at)
  - [array.remove_last](#arrayremove_last)
  - [array.remove_range](#arrayremove_range)
- [Searching, sorting and slicing](#searching-sorting-and-slicing)
  - [array.find](#arrayfind)
  - [array.find_by_ref](#arrayfind_by_ref)
  - [array.contains](#arraycontains)
  - [array.sort](#arraysort)
  - [array.less](#arrayless)
  - [array.sort_descending](#arraysort_descending)
  - [array.reverse](#arrayreverse)
  - [array.slice](#arrayslice)
  - [array.join](#arrayjoin)

## About arrays

An array is a reference type: `array<int> a;` makes an array, and `array<int>@ b = a;` makes a second handle to the same array. Assigning with `=` (`array<int> c = a;` or `c = a;`) copies the elements.

The range rules are the same for every method:

- An element index must lie from 0 to `length() - 1`.
- A start or insert position must lie from 0 to `length()`.
- A count that runs past the end is cut at the end; -1 means "to the end".
- An index or start outside its range throws `index out of range`; any other negative count throws `negative count`.
- An array holds at most 2147483647 elements. Running out of memory throws `out of memory`.

Arrays of `bool`, integer, `float`, `double`, enum and `string` elements are searched, compared and sorted directly in native code. Arrays of other types use the type's `opEquals` and `opCmp` methods. While such a search, comparison or sort runs (`opEquals` and `opCmp` are script code), the array may not shrink: `remove_at`, `remove_last`, `remove_range`, `clear`, a shrinking `resize` and an assignment throw `the array changed while it was searched` or `the array changed while it was sorted` and change nothing.

Some objects cannot be copied:

- a `file` or a `pack`;
- an object of a class whose `opAssign` for its own type is deleted, or that has an `opAssign` for other types only;
- an object of a class that inherits from such a class or has such an object as a member.

A script that copies one (`a = b`, a parameter or a result by value) does not compile, and the message names the class, says why and what to write. Most often that is one of these two in your class, copying what a copy should have:

- The constructor `enemy(const enemy&in other)`. With the constructor alone you can make new objects (`enemy b = a;`), but `b = a` for an object or an array that is there already needs the `opAssign`.
- The method `enemy& opAssign(const enemy&in other)`.

An array of such a class works as long as nothing copies its elements:

- `resize` it and fill the elements in place, or use an array of handles.
- The methods that store or make a copy (`insert_last`, `insert_at`, `slice`, `=` and the factory with a value) throw the same text as an exception, and nothing changes. The same goes for an array of such arrays.
- An object that has such an array as a member can be copied while that array is empty. Otherwise the copy throws, and an assignment between two arrays of these objects can then have changed the left one in part.

```angelscript
class enemy
{
int health = 10;
file sounds; // A file cannot be copied, so an enemy cannot either.
}
void main()
{
array<enemy> pack_of_wolves(3); // Makes new ones: no copy.
pack_of_wolves[1].health = 5;
array<enemy@> all;
all.insert_last(pack_of_wolves[1]); // A handle to the same enemy: no copy.
try
{
pack_of_wolves.insert_last(all[0]);
}
catch
{
// "An object of class 'enemy' cannot be copied: its member 'sounds' of type 'file' cannot be assigned. Give 'enemy' the constructor
// 'enemy(const enemy &in)' or the method 'enemy &opAssign(const enemy &in)'"
string reason = exception_info();
}
}
```

A class that has no `opAssign` of its own but inherits one, such as `class boss : enemy`, is copied whole all the same: `b = a` between two `boss` objects runs the `opAssign` of `enemy` and then copies the members that `boss` adds. Writing the call yourself, `b.opAssign(a)`, runs that method alone.

[Back to contents](#contents)

### class array

```declaration
class array<T>
```

The array type. `T` is any type a variable can have, handles included: `array<string>`, `array<array<int>>`, `array<item@>`.

```angelscript
class item
{
string name;
}
void main()
{
array<int> scores;
array<string> names = {"Ada", "Grace"};
array<item@> bag;
bag.insert_last(item());
}
```

[Back to contents](#contents)

### array factories

```declaration
array<T>@ array()
array<T>@ array(int length)
array<T>@ array(int length, const T&in value)
```

Make a new array: empty, with `length` default values (0, false, `""` or default objects), or with `length` copies of `value`. The one with only a length is explicit: write `array<int> a(5);`.

- Parameters:
  - `length`: the number of elements.
  - `value`: the value of every element.
- Returns: a handle to the new array.
- Errors: `negative count` for a negative length; `out of memory`.

```angelscript
void main()
{
array<int> none;
array<int> zeros(3); // 0, 0, 0
array<string> blanks(2, "-"); // "-", "-"
}
```

[Back to contents](#contents)

### array initializer list

```declaration
array<T> = { repeat T }
```

An array written as a list of values in braces. The values must have the element type, or convert to it.

- Errors: `out of memory`.

```angelscript
void main()
{
array<int> primes = {2, 3, 5, 7};
array<array<int>> grid = {{1, 2}, {3, 4}};
int corner = grid[1][1]; // 4
}
```

[Back to contents](#contents)

## Reading and changing elements

Reading and writing elements, copying and comparing whole arrays.

[Back to contents](#contents)

### array indexing

```declaration
T& array<T>::opIndex(int index)
const T& array<T>::opIndex(int index) const
```

`a[i]` is the element at index `i`, to read or to assign to.

- Parameters: `index`, 0 to `length() - 1`.
- Returns: a reference to the element.
- Errors: `index out of range`.

```angelscript
void main()
{
array<int> lives = {3, 3};
lives[1] = 2;
int first = lives[0]; // 3
try
{
lives[2] = 1;
}
catch
{
string reason = exception_info(); // "index out of range"
}
}
```

[Back to contents](#contents)

### array assignment

```declaration
array<T>& array<T>::opAssign(const array<T>&in)
```

`a = b` makes `a` hold a copy of every element of `b`: values are copied, and handle elements are copied as handles to the same objects.

- Returns: the array itself.
- Errors: `out of memory`; the texts of [About arrays](#about-arrays) for elements that cannot be copied and for a busy array.

```angelscript
void main()
{
array<int> a = {1, 2};
array<int> b;
b = a;
b[0] = 9;
int unchanged = a[0]; // 1
}
```

[Back to contents](#contents)

### array comparison

```declaration
bool array<T>::opEquals(const array<T>&in) const
```

`a == b` is true when both arrays have the same length and each pair of elements is equal. Elements that are objects are compared with their own `opEquals` (or `opCmp`); `NaN` equals nothing.

- Returns: true for equal arrays.
- Errors: `type "<name>" has no opEquals or opCmp method` for elements that cannot be compared.

```angelscript
void main()
{
array<string> a = {"x", "y"};
array<string> b = {"x", "y"};
bool same = a == b; // true
}
```

[Back to contents](#contents)

### array foreach loop

```declaration
int array<T>::opForBegin() const
bool array<T>::opForEnd(int) const
int array<T>::opForNext(int) const
const T& array<T>::opForValue0(int index) const
int array<T>::opForValue1(int index) const
```

These methods let `foreach` walk an array: you never call them yourself. `foreach(T value : a)` visits each element in order, and `foreach(T value, int index : a)` also gives its index. The value is read-only.

```angelscript
void main()
{
array<int> points = {10, 20, 30};
int total = 0;
int index_sum = 0;
foreach(int value, int index : points)
{
total += value;
index_sum += index;
}
// total is 60, index_sum is 3
}
```

[Back to contents](#contents)

### array.length

```declaration
int array<T>::length() const
```

The number of elements.

- Returns: the length.

```angelscript
void main()
{
array<string> names = {"Ada", "Grace"};
for(int i = 0; i < names.length(); i++)
{
names[i] = names[i].upper();
}
}
```

[Back to contents](#contents)

### array.empty

```declaration
bool array<T>::empty() const
```

Whether the array has no elements.

- Returns: true for an empty array.

```angelscript
void main()
{
array<int> queue;
bool nothing = queue.empty(); // true
}
```

[Back to contents](#contents)

## Growing and shrinking an array

Adding and removing elements.

[Back to contents](#contents)

### array.resize

```declaration
void array<T>::resize(int length)
```

Sets the number of elements. New elements get default values; elements past the new length are removed.

- Parameters: `length`, the new length.
- Errors: `negative count`; `out of memory`.

```angelscript
void main()
{
array<int> slots = {1, 2, 3};
slots.resize(5); // 1, 2, 3, 0, 0
slots.resize(1); // 1
}
```

[Back to contents](#contents)

### array.reserve

```declaration
void array<T>::reserve(int length)
```

Makes room for at least `length` elements without changing the length, so adding that many later never moves the elements. Arrays grow by themselves; reserve only saves time when you know the size in advance.

- Parameters: `length`, the room to make.
- Errors: `negative count`; `out of memory`.

```angelscript
void main()
{
array<int> squares;
squares.reserve(100);
for(int i = 0; i < 100; i++)
{
squares.insert_last(i * i);
}
}
```

[Back to contents](#contents)

### array.clear

```declaration
void array<T>::clear()
```

Removes every element.

- Errors: the busy-array texts of [About arrays](#about-arrays).

```angelscript
void main()
{
array<string> log = {"a", "b"};
log.clear();
int left = log.length(); // 0
}
```

[Back to contents](#contents)

### array.insert_at

```declaration
void array<T>::insert_at(int index, const T&in value)
void array<T>::insert_at(int index, const array<T>&inout values)
```

Inserts one value, or every element of another array, in front of the element at `index`.

- Parameters:
  - `index`: 0 to `length()`; `length()` adds at the end.
  - `value`: the value to insert.
  - `values`: an array whose elements are inserted in order; it may be the array itself.
- Errors: `index out of range`; `out of memory`.

```angelscript
void main()
{
array<int> numbers = {1, 4};
numbers.insert_at(1, 2); // 1, 2, 4
array<int> more = {3};
numbers.insert_at(2, more); // 1, 2, 3, 4
}
```

[Back to contents](#contents)

### array.insert_last

```declaration
void array<T>::insert_last(const T&in value)
```

Adds a value at the end.

- Parameters: `value`, the value to add.
- Errors: `out of memory`.

```angelscript
void main()
{
array<string> queue;
queue.insert_last("first");
queue.insert_last("second");
}
```

[Back to contents](#contents)

### array.remove_at

```declaration
void array<T>::remove_at(int index)
```

Removes the element at `index`; the elements after it move one place forward.

- Parameters: `index`, 0 to `length() - 1`.
- Errors: `index out of range`; the busy-array texts of [About arrays](#about-arrays).

```angelscript
void main()
{
array<string> items = {"key", "map", "torch"};
items.remove_at(1); // "key", "torch"
}
```

[Back to contents](#contents)

### array.remove_last

```declaration
void array<T>::remove_last()
```

Removes the last element.

- Errors: `index out of range` on an empty array; the busy-array texts of [About arrays](#about-arrays).

```angelscript
void main()
{
array<int> stack = {1, 2, 3};
int top = stack[stack.length() - 1]; // 3
stack.remove_last(); // 1, 2
}
```

[Back to contents](#contents)

### array.remove_range

```declaration
void array<T>::remove_range(int start, int count = -1)
```

Removes `count` elements from `start` on.

- Parameters:
  - `start`: the first element to remove, 0 to `length()`.
  - `count`: how many; -1, or a count past the end, removes everything to the end.
- Errors: `index out of range`; `negative count`; the busy-array texts of [About arrays](#about-arrays).

```angelscript
void main()
{
array<int> numbers = {1, 2, 3, 4, 5};
numbers.remove_range(1, 2); // 1, 4, 5
numbers.remove_range(1); // 1
}
```

[Back to contents](#contents)

## Searching, sorting and slicing

Finding values, putting them in order and copying parts.

[Back to contents](#contents)

### array.find

```declaration
int array<T>::find(const T&in value, int start = 0) const
```

The index of the first element equal to `value`, at or after `start`. Elements that are objects are compared with their type's `opEquals` (or `opCmp`). For an array of handles, the objects the handles point to are compared.

- Parameters:
  - `value`: the value to look for.
  - `start`: where to start, 0 to `length()`.
- Returns: the index, or -1.
- Errors: `index out of range` for `start`; `type "<name>" has no opEquals or opCmp method`.

```angelscript
void main()
{
array<string> names = {"Ada", "Grace", "Ada"};
int first = names.find("Ada"); // 0
int next = names.find("Ada", 1); // 2
int none = names.find("Linus"); // -1
}
```

[Back to contents](#contents)

### array.find_by_ref

```declaration
int array<T>::find_by_ref(const T&in value, int start = 0) const
```

For an array of handles: the index of the first handle that points to the very same object as `value`, at or after `start`. For other arrays it is the same as [array.find](#arrayfind).

- Parameters:
  - `value`: the handle to look for.
  - `start`: where to start, 0 to `length()`.
- Returns: the index, or -1.
- Errors: `index out of range` for `start`.

```angelscript
class enemy
{
int health = 10;
}
void main()
{
enemy a;
enemy b;
array<enemy@> enemies = {a, b};
int where = enemies.find_by_ref(b); // 1
}
```

[Back to contents](#contents)

### array.contains

```declaration
bool array<T>::contains(const T&in value) const
```

Whether an element equal to `value` exists; [array.find](#arrayfind) compares the same way.

- Parameters: `value`, the value to look for.
- Returns: true when one is found.
- Errors: `type "<name>" has no opEquals or opCmp method`.

```angelscript
void main()
{
array<int> keys = {3, 7};
bool has_seven = keys.contains(7); // true
}
```

[Back to contents](#contents)

### array.sort

```declaration
void array<T>::sort()
void array<T>::sort(array<T>::less&in compare)
```

Sorts the elements from smallest to largest. Without a function, elements are ordered by `<` for numbers and strings (strings by bytes) and by `opCmp` for objects; `NaN` goes last. With a [less function](#arrayless), the function decides.

A sort by `opCmp` or by a function is stable (equal elements keep their order) and all or nothing: it sorts a copy and writes it back only when every comparison finished, so an exception in a comparison leaves the array as it was and passes the exception on.

- Parameters: `compare`, a function that returns true when its first argument comes first.
- Errors: `type "<name>" has no opCmp method`; `the compare function is null`; `the array changed while it was sorted` when a comparison adds elements to the array; any exception a comparison throws.

```angelscript
bool by_length(const string&in a, const string&in b)
{
return a.length() < b.length();
}
void main()
{
array<int> numbers = {3, 1, 2};
numbers.sort(); // 1, 2, 3
array<string> words = {"ccc", "a", "bb"};
words.sort(by_length); // "a", "bb", "ccc"
}
```

[Back to contents](#contents)

### array.less

```declaration
funcdef bool array<T>::less(const T&in a, const T&in b)
```

The kind of function [array.sort](#arraysort) takes: it returns true when `a` must come before `b`. For an array of values, write the parameters as `const int&in` or `const string&in`. For an array of handles, the objects are read-only: for `array<player@>` write `const player@ const&in`.

```angelscript
class player
{
string name;
int score;
}
bool higher_score(const player@ const&in a, const player@ const&in b)
{
return a.score > b.score;
}
void main()
{
array<player@> players = {player(), player()};
players[0].score = 5;
players[1].score = 9;
players.sort(higher_score); // the player with 9 first
}
```

[Back to contents](#contents)

### array.sort_descending

```declaration
void array<T>::sort_descending()
```

Sorts from largest to smallest, by the same rules as [array.sort](#arraysort) without a function; `NaN` still goes last.

- Errors: as [array.sort](#arraysort).

```angelscript
void main()
{
array<double> times = {2.5, 9.0, 4.25};
times.sort_descending(); // 9.0, 4.25, 2.5
}
```

[Back to contents](#contents)

### array.reverse

```declaration
void array<T>::reverse()
```

Puts the elements in the opposite order.

```angelscript
void main()
{
array<int> order = {1, 2, 3};
order.reverse(); // 3, 2, 1
}
```

[Back to contents](#contents)

### array.slice

```declaration
array<T>@ array<T>::slice(int start, int count = -1) const
```

A new array holding a copy of `count` elements from `start` on.

- Parameters:
  - `start`: the first element, 0 to `length()`.
  - `count`: how many; -1, or a count past the end, takes everything to the end.
- Returns: the new array.
- Errors: `index out of range`; `negative count`; `out of memory`.

```angelscript
void main()
{
array<int> numbers = {1, 2, 3, 4};
array<int>@ middle = numbers.slice(1, 2); // 2, 3
}
```

[Back to contents](#contents)

### array.join

```declaration
string array<T>::join(const T&in separator) const
```

For an array of strings: the elements joined with the separator between each two, as the global [join](string.md#join) does. Other element types cannot call it with a string separator, and throw `join needs an array of strings` otherwise.

- Parameters: `separator`, the text between the elements.
- Returns: the joined text; `""` for an empty array.
- Errors: `out of memory`.

```angelscript
void main()
{
array<string> path = {"sounds", "doors", "open.ogg"};
string joined = path.join("/"); // "sounds/doors/open.ogg"
}
```

[Back to contents](#contents)
