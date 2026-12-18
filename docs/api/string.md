# string

The `string` type holds UTF-8 text. Lengths, indices and counts are in characters (Unicode code points), never in bytes, except in `byte_length` and `byte_at`. Part of the [Zodiac reference](index.md).

## Contents

- [About strings](#about-strings)
  - [class string](#class-string)
  - [string constructors](#string-constructors)
- [string operators](#string-operators)
  - [string assignment](#string-assignment)
  - [string concatenation](#string-concatenation)
  - [string append](#string-append)
  - [string comparison](#string-comparison)
  - [string indexing](#string-indexing)
- [string length and characters](#string-length-and-characters)
  - [string.length](#stringlength)
  - [string.byte_length](#stringbyte_length)
  - [string.empty](#stringempty)
  - [string.code_at](#stringcode_at)
  - [string.byte_at](#stringbyte_at)
- [Searching in a string](#searching-in-a-string)
  - [string.find](#stringfind)
  - [string.rfind](#stringrfind)
  - [string.contains](#stringcontains)
  - [string.starts_with](#stringstarts_with)
  - [string.ends_with](#stringends_with)
  - [string.count](#stringcount)
- [Taking strings apart and building them](#taking-strings-apart-and-building-them)
  - [string.substr](#stringsubstr)
  - [string.left](#stringleft)
  - [string.right](#stringright)
  - [string.split](#stringsplit)
  - [string.replace](#stringreplace)
  - [string.insert](#stringinsert)
  - [string.erase](#stringerase)
  - [string.repeat](#stringrepeat)
  - [string.reverse](#stringreverse)
- [Case, spaces and normal form](#case-spaces-and-normal-form)
  - [string.trim](#stringtrim)
  - [string.trim_left](#stringtrim_left)
  - [string.trim_right](#stringtrim_right)
  - [string.lower](#stringlower)
  - [string.upper](#stringupper)
  - [string.normalize](#stringnormalize)
- [Numbers in strings](#numbers-in-strings)
  - [string.to_number](#stringto_number)
  - [string.to_int](#stringto_int)
  - [string.is_number](#stringis_number)
  - [string.is_digits](#stringis_digits)
  - [string.hash](#stringhash)
- [Global string functions](#global-string-functions)
  - [join](#join)
  - [format](#format)

## About strings

A string is a value: assigning or passing one copies the text, and changing the copy never changes the original. Every method below that returns a string returns a new one and leaves the original as it was.

Text is kept byte for byte, even when it is not valid UTF-8. A byte that does not start a well-formed UTF-8 sequence counts as one character of its own, so lengths and indices stay consistent for any bytes, and no method ever splits a character.

The range rules are the same everywhere:

- An index of one character must lie from 0 to `length() - 1`.
- A start position must lie from 0 to `length()`.
- A count that runs past the end is cut at the end.
- A count of -1 means "to the end". Any other negative count throws `negative count`.
- An index or start outside its range throws `index out of range`.
- A string holds at most 2147483646 bytes. A longer result throws `out of memory`.

[Back to contents](#contents)

### class string

```declaration
class string
```

The text type. A string literal such as `"hello"` is a `string`. Write a string without a value (`string name;`) to get an empty string.

```angelscript
void main()
{
string greeting = "Merhaba";
string empty_text;
bool nothing = empty_text.empty(); // true
}
```

[Back to contents](#contents)

### string constructors

```declaration
string::string()
string::string(const string&in)
string::string(bool)
string::string(int8)
string::string(int16)
string::string(int)
string::string(int64)
string::string(uint8)
string::string(uint16)
string::string(uint)
string::string(uint64)
string::string(float)
string::string(double)
```

Makes a string: empty, a copy of another string, or the text of a number or a bool. The number and bool constructors are explicit: write `string(42)`.

- Numbers are written exactly for their own type. Integers have no decimal point. A `double` gets the shortest text that reads back as the same `double`, and a `float` the shortest that reads back as the same `float`, so `string(0.1f)` is `"0.1"`.
- Numbers from 0.0000001 up to below 1e21 (either sign) are written in plain notation (`"0.0001"`, `"100000"`); others use an exponent (`"1e+21"`, `"1e-8"`). Infinity and NaN are `"inf"`, `"-inf"` and `"nan"`, and negative zero is `"0"`.
- A bool is `"true"` or `"false"`.
- Parameters: the value to write.
- Errors: `out of memory`.

```angelscript
void main()
{
string count = string(42); // "42"
string half = string(0.5); // "0.5"
string big = string(1e21); // "1e+21"
string flag = string(true); // "true"
}
```

[Back to contents](#contents)

## string operators

The operators: `=`, `+`, `+=`, `==`, `!=`, `<`, `<=`, `>`, `>=` and `s[i]`. AngelScript calls the methods below for them; you write the operators.

[Back to contents](#contents)

### string assignment

```declaration
string& string::opAssign(const string&in)
string& string::opAssign(bool)
string& string::opAssign(int8)
string& string::opAssign(int16)
string& string::opAssign(int)
string& string::opAssign(int64)
string& string::opAssign(uint8)
string& string::opAssign(uint16)
string& string::opAssign(uint)
string& string::opAssign(uint64)
string& string::opAssign(float)
string& string::opAssign(double)
```

`s = value` replaces the text with a copy of another string, or with the text of a number or bool, written as the [string constructors](#string-constructors) write them.

- Returns: the string itself.
- Errors: `out of memory`.

```angelscript
void main()
{
string text = "old";
text = 3; // "3"
text = 2.5; // "2.5"
text = false; // "false"
}
```

[Back to contents](#contents)

### string concatenation

```declaration
string string::opAdd(const string&in) const
string string::opAdd(bool) const
string string::opAdd(int8) const
string string::opAdd(int16) const
string string::opAdd(int) const
string string::opAdd(int64) const
string string::opAdd(uint8) const
string string::opAdd(uint16) const
string string::opAdd(uint) const
string string::opAdd(uint64) const
string string::opAdd(float) const
string string::opAdd(double) const
string string::opAdd_r(bool) const
string string::opAdd_r(int8) const
string string::opAdd_r(int16) const
string string::opAdd_r(int) const
string string::opAdd_r(int64) const
string string::opAdd_r(uint8) const
string string::opAdd_r(uint16) const
string string::opAdd_r(uint) const
string string::opAdd_r(uint64) const
string string::opAdd_r(float) const
string string::opAdd_r(double) const
```

`a + b` joins two strings, or a string and a number or bool on either side, into a new string. Numbers and bools are written as the [string constructors](#string-constructors) write them. `opAdd_r` is the form with the number on the left.

- Returns: the joined text.
- Errors: `out of memory`.

```angelscript
void main()
{
int score = 120;
string line = "Score: " + score; // "Score: 120"
string time_left = 1.5 + " seconds"; // "1.5 seconds"
}
```

[Back to contents](#contents)

### string append

```declaration
string& string::opAddAssign(const string&in)
string& string::opAddAssign(bool)
string& string::opAddAssign(int8)
string& string::opAddAssign(int16)
string& string::opAddAssign(int)
string& string::opAddAssign(int64)
string& string::opAddAssign(uint8)
string& string::opAddAssign(uint16)
string& string::opAddAssign(uint)
string& string::opAddAssign(uint64)
string& string::opAddAssign(float)
string& string::opAddAssign(double)
```

`s += value` adds a string, or the text of a number or bool, to the end of `s`. Building a long string with `+=` in a loop is fast: the string grows in place.

- Returns: the string itself.
- Errors: `out of memory`.

```angelscript
void main()
{
string list = "Items:";
for(int i = 1; i <= 3; i++)
{
list += " ";
list += i;
}
// list is "Items: 1 2 3"
}
```

[Back to contents](#contents)

### string comparison

```declaration
bool string::opEquals(const string&in) const
int string::opCmp(const string&in) const
```

`==` and `!=` compare two strings byte for byte. `<`, `<=`, `>` and `>=` order them by their bytes, which for valid UTF-8 is the order of the code points. The comparison is case-sensitive and does not depend on any language: use [string.lower](#stringlower) on both sides to compare without case.

- Returns: `opEquals` gives true for the same bytes; `opCmp` gives a negative number, 0 or a positive number.

```angelscript
void main()
{
bool same = "abc" == "abc"; // true
bool before = "apple" < "banana"; // true
bool upper_first = "Zebra" < "apple"; // true: "Z" comes before "a"
}
```

[Back to contents](#contents)

### string indexing

```declaration
string string::get_opIndex(int) const
```

`s[i]` reads the character at index `i` as a one-character string. It is read-only: assigning to `s[i]` does not compile. Use [string.insert](#stringinsert) and [string.erase](#stringerase), or [string.substr](#stringsubstr), to change text.

- Parameters: the character index, 0 to `length() - 1`.
- Returns: that character.
- Errors: `index out of range`.

```angelscript
void main()
{
string word = "şeker";
string first = word[0]; // "ş"
string last = word[word.length() - 1]; // "r"
try
{
string none = word[5];
}
catch
{
string reason = exception_info(); // "index out of range"
}
}
```

[Back to contents](#contents)

## string length and characters

How long a string is, and what is in it at a place.

[Back to contents](#contents)

### string.length

```declaration
int string::length() const
```

The number of characters. The count is remembered, so calling it in a loop condition costs nothing extra.

- Returns: the length in characters.

```angelscript
void main()
{
int letters = "ağaç".length(); // 4
int bytes = "ağaç".byte_length(); // 6
}
```

[Back to contents](#contents)

### string.byte_length

```declaration
int string::byte_length() const
```

The number of bytes of the UTF-8 text. It equals `length()` only when every character is ASCII.

- Returns: the length in bytes.

```angelscript
void main()
{
int bytes = "é".byte_length(); // 2
}
```

[Back to contents](#contents)

### string.empty

```declaration
bool string::empty() const
```

Whether the string has no characters.

- Returns: true for `""`.

```angelscript
void main()
{
string name;
if(name.empty())
{
name = "Player";
}
}
```

[Back to contents](#contents)

### string.code_at

```declaration
const uint& string::code_at(int) const
```

The Unicode code point of the character at an index. A byte that is not valid UTF-8 gives U+FFFD (65533).

- Parameters: the character index, 0 to `length() - 1`.
- Returns: the code point.
- Errors: `index out of range`.

```angelscript
void main()
{
uint a = "A".code_at(0); // 65
uint g = "ğ".code_at(0); // 287
}
```

[Back to contents](#contents)

### string.byte_at

```declaration
const uint8& string::byte_at(int) const
```

One byte of the UTF-8 text, for file formats and checksums.

- Parameters: the byte index, 0 to `byte_length() - 1`.
- Returns: the byte, 0 to 255.
- Errors: `index out of range`.

```angelscript
void main()
{
string text = "é";
uint8 first = text.byte_at(0); // 195
uint8 second = text.byte_at(1); // 169
}
```

[Back to contents](#contents)

## Searching in a string

Every search compares bytes and matches only whole characters.

[Back to contents](#contents)

### string.find

```declaration
int string::find(const string&in needle, int start = 0) const
```

Finds the first place `needle` starts at or after the character index `start`.

- Parameters:
  - `needle`: the text to look for. An empty one matches at `start`.
  - `start`: where to start looking, 0 to `length()`.
- Returns: the character index of the match, or -1.
- Errors: `index out of range` when `start` is outside 0 to `length()`.

```angelscript
void main()
{
string line = "one, two, three";
int first = line.find(","); // 3
int second = line.find(",", first + 1); // 8
int none = line.find("four"); // -1
}
```

[Back to contents](#contents)

### string.rfind

```declaration
int string::rfind(const string&in needle, int start = -1) const
```

Finds the last place `needle` starts at or before the character index `start`.

- Parameters:
  - `needle`: the text to look for. An empty one matches at `start`.
  - `start`: the last index a match may start at, 0 to `length()`, or -1 for the end.
- Returns: the character index of the match, or -1.
- Errors: `index out of range` when `start` is not -1 and outside 0 to `length()`.

```angelscript
void main()
{
string path = "sounds/weapons/shot.ogg";
int slash = path.rfind("/"); // 14
string file_name = path.substr(slash + 1); // "shot.ogg"
}
```

[Back to contents](#contents)

### string.contains

```declaration
bool string::contains(const string&in) const
```

Whether the text appears anywhere in the string.

- Parameters: the text to look for. Every string contains `""`.
- Returns: true when it appears.

```angelscript
void main()
{
bool found = "game over".contains("over"); // true
}
```

[Back to contents](#contents)

### string.starts_with

```declaration
bool string::starts_with(const string&in) const
```

Whether the string begins with the text.

- Parameters: the prefix.
- Returns: true when the string begins with it.

```angelscript
void main()
{
string command = "/say hello";
if(command.starts_with("/say "))
{
string message = command.substr(5); // "hello"
}
}
```

[Back to contents](#contents)

### string.ends_with

```declaration
bool string::ends_with(const string&in) const
```

Whether the string ends with the text.

- Parameters: the suffix.
- Returns: true when the string ends with it.

```angelscript
void main()
{
bool sound = "music.ogg".ends_with(".ogg"); // true
}
```

[Back to contents](#contents)

### string.count

```declaration
int string::count(const string&in) const
```

Counts the places the text appears, without overlaps: `"aaaa".count("aa")` is 2.

- Parameters: the text to count. An empty one counts 0.
- Returns: the number of matches.

```angelscript
void main()
{
int commas = "a,b,c".count(","); // 2
int pairs = "aaaa".count("aa"); // 2
}
```

[Back to contents](#contents)

## Taking strings apart and building them

These methods return a new string or array and leave the original unchanged.

[Back to contents](#contents)

### string.substr

```declaration
string string::substr(int start, int count = -1) const
```

The part of the string that starts at a character index.

- Parameters:
  - `start`: the first character, 0 to `length()`.
  - `count`: how many characters; -1, or a count past the end, takes everything to the end.
- Returns: the part.
- Errors: `index out of range` for `start`; `negative count` for a count below -1.

```angelscript
void main()
{
string text = "Zodiac kit";
string word = text.substr(0, 6); // "Zodiac"
string rest = text.substr(7); // "kit"
}
```

[Back to contents](#contents)

### string.left

```declaration
string string::left(int) const
```

The first characters of the string.

- Parameters: how many characters; a count past the end takes the whole string.
- Returns: those characters.
- Errors: `negative count` for any negative count.

```angelscript
void main()
{
string start = "keyboard".left(3); // "key"
}
```

[Back to contents](#contents)

### string.right

```declaration
string string::right(int) const
```

The last characters of the string.

- Parameters: how many characters; a count past the start takes the whole string.
- Returns: those characters.
- Errors: `negative count` for any negative count.

```angelscript
void main()
{
string extension = "save.dat".right(3); // "dat"
}
```

[Back to contents](#contents)

### string.split

```declaration
array<string>@ string::split(const string&in delimiter, bool keep_empty = true) const
```

Cuts the string at every match of `delimiter`.

- Parameters:
  - `delimiter`: the text between parts. An empty delimiter splits the string into its characters.
  - `keep_empty`: false leaves out the empty parts (two delimiters in a row, or one at either end).
- Returns: a new array of the parts. Splitting `""` with `keep_empty` true gives one empty part.
- Errors: `out of memory`.

```angelscript
void main()
{
array<string>@ parts = "red,,blue".split(","); // "red", "", "blue"
array<string>@ words = "red,,blue".split(",", false); // "red", "blue"
array<string>@ letters = "abc".split(""); // "a", "b", "c"
}
```

[Back to contents](#contents)

### string.replace

```declaration
string string::replace(const string&in old_text, const string&in new_text, bool all = true) const
```

Replaces matches of `old_text` with `new_text`, from left to right without overlaps.

- Parameters:
  - `old_text`: the text to replace. An empty one changes nothing.
  - `new_text`: what to put in its place.
  - `all`: false replaces the first match only.
- Returns: the changed copy.
- Errors: `out of memory`.

```angelscript
void main()
{
string text = "a-b-c";
string spaced = text.replace("-", " "); // "a b c"
string once = text.replace("-", "+", false); // "a+b-c"
}
```

[Back to contents](#contents)

### string.insert

```declaration
string string::insert(int index, const string&in text) const
```

Puts text in front of the character at `index`.

- Parameters:
  - `index`: 0 to `length()`; `length()` adds the text at the end.
  - `text`: the text to insert.
- Returns: the changed copy.
- Errors: `index out of range`.

```angelscript
void main()
{
string word = "gam";
string fixed = word.insert(3, "e"); // "game"
}
```

[Back to contents](#contents)

### string.erase

```declaration
string string::erase(int start, int count = -1) const
```

Removes characters from `start` on.

- Parameters:
  - `start`: the first character to remove, 0 to `length()`.
  - `count`: how many; -1, or a count past the end, removes everything to the end.
- Returns: the changed copy.
- Errors: `index out of range` for `start`; `negative count` for a count below -1.

```angelscript
void main()
{
string text = "hello world";
string short_text = text.erase(5); // "hello"
string no_o = text.erase(4, 1); // "hell world"
}
```

[Back to contents](#contents)

### string.repeat

```declaration
string string::repeat(int) const
```

The string written a number of times in a row.

- Parameters: how many times; 0 gives `""`.
- Returns: the repeated text.
- Errors: `negative count` for a negative count; `out of memory` for a result that is too long.

```angelscript
void main()
{
string line = "-".repeat(10); // "----------"
}
```

[Back to contents](#contents)

### string.reverse

```declaration
string string::reverse() const
```

The characters in reverse order. Each character keeps its own bytes, so UTF-8 text stays valid.

- Returns: the reversed text.

```angelscript
void main()
{
string backwards = "kayak".reverse(); // "kayak"
string turkish = "çay".reverse(); // "yaç"
}
```

[Back to contents](#contents)

## Case, spaces and normal form

Trimming, case mapping and Unicode normalization.

[Back to contents](#contents)

### string.trim

```declaration
string string::trim() const
```

Removes white space from both ends: every Unicode White_Space character, such as spaces, tabs, line breaks and the no-break space.

- Returns: the trimmed copy.

```angelscript
void main()
{
string typed = "  yes \n";
string answer = typed.trim(); // "yes"
}
```

[Back to contents](#contents)

### string.trim_left

```declaration
string string::trim_left() const
```

Removes white space from the start only.

- Returns: the trimmed copy.

```angelscript
void main()
{
string text = "  indented".trim_left(); // "indented"
}
```

[Back to contents](#contents)

### string.trim_right

```declaration
string string::trim_right() const
```

Removes white space from the end only.

- Returns: the trimmed copy.

```angelscript
void main()
{
string text = "line\r\n".trim_right(); // "line"
}
```

[Back to contents](#contents)

### string.lower

```declaration
string string::lower() const
string string::lower(const string&in locale) const
```

The text in lower case, one character for one character (Unicode simple case mapping). Without a locale the mapping is the same for every language. With the locale `"tr"` or `"az"` (any case, optionally followed by `-` or `_` and a region, such as `"tr-TR"`), Turkish and Azerbaijani rules apply: `"I"` becomes `"ı"` and `"İ"` becomes `"i"`. Any other locale is the same as none.

- Parameters: `locale`, the language code.
- Returns: the lower-case copy.

```angelscript
void main()
{
string plain = "IŞIK".lower(); // "işik"
string turkish = "IŞIK".lower("tr"); // "ışık"
}
```

[Back to contents](#contents)

### string.upper

```declaration
string string::upper() const
string string::upper(const string&in locale) const
```

The text in upper case, one character for one character. With the locale `"tr"` or `"az"`, `"i"` becomes `"İ"` and `"ı"` becomes `"I"`; see [string.lower](#stringlower) for the locale rules.

- Parameters: `locale`, the language code.
- Returns: the upper-case copy.

```angelscript
void main()
{
string plain = "istanbul".upper(); // "ISTANBUL"
string turkish = "istanbul".upper("tr"); // "İSTANBUL"
}
```

[Back to contents](#contents)

### string.normalize

```declaration
string string::normalize() const
```

The text in Unicode Normalization Form C: a letter and a combining accent become the single precomposed character where one exists. Text typed on different systems can spell the same word with different bytes; normalize both before comparing them. Bytes that are not valid UTF-8 are kept, and nothing composes across them.

- Returns: the normalized copy.

```angelscript
void main()
{
string composed = "ç"; // "ç" as one code point
string decomposed = "ç"; // "c" and a combining cedilla
bool same = composed == decomposed.normalize(); // true
}
```

[Back to contents](#contents)

## Numbers in strings

Reading numbers from text, and checking text before reading it.

[Back to contents](#contents)

### string.to_number

```declaration
double string::to_number() const
```

Reads the whole string as a decimal number: an optional sign, digits with an optional decimal point (digits on at least one side), and an optional exponent (`e` or `E`, an optional sign, digits). No white space is allowed; trim the text first. `"inf"` and `"nan"` are not numbers. A number too large for a `double` gives infinity.

- Returns: the value, correctly rounded.
- Errors: `"<text>" is not a number`. The text is cut to 64 characters followed by `...` when it is longer, and control characters are shown escaped, a line break as `\n`, a tab as `\t`.

```angelscript
void main()
{
double speed = "2.5".to_number(); // 2.5
double big = "1e3".to_number(); // 1000
try
{
double bad = "12 apples".to_number();
}
catch
{
string reason = exception_info(); // "\"12 apples\" is not a number"
}
}
```

[Back to contents](#contents)

### string.to_int

```declaration
int64 string::to_int() const
```

Reads the whole string as an integer. An integer text is read exactly, and one beyond the `int64` range gives the nearest limit. Any other number (`"2.9"`, `"1e3"`) is cut toward zero.

- Returns: the value.
- Errors: `"<text>" is not a number`, as [string.to_number](#stringto_number) gives it.

```angelscript
void main()
{
int64 level = "12".to_int(); // 12
int64 cut = "-2.9".to_int(); // -2
}
```

[Back to contents](#contents)

### string.is_number

```declaration
bool string::is_number() const
```

Whether [string.to_number](#stringto_number) would read the string without an error.

- Returns: true for a number.

```angelscript
void main()
{
string typed = "3.75";
double value = 0;
if(typed.is_number())
{
value = typed.to_number();
}
}
```

[Back to contents](#contents)

### string.is_digits

```declaration
bool string::is_digits() const
```

Whether the string is not empty and every character is an ASCII digit, 0 to 9. A sign, a point or a space makes it false.

- Returns: true for digits only.

```angelscript
void main()
{
bool code = "0042".is_digits(); // true
bool negative = "-42".is_digits(); // false
}
```

[Back to contents](#contents)

### string.hash

```declaration
uint64 string::hash() const
```

A 64-bit hash of the bytes. It is the same on every system and in every run of every game, so you may store it in a save file or send it over a network. It is no cryptographic hash: do not use it for passwords or to detect deliberate tampering.

- Returns: the hash.

```angelscript
void main()
{
uint64 first = "level 1".hash();
uint64 again = "level 1".hash();
bool same = first == again; // true
}
```

[Back to contents](#contents)

## Global string functions

Functions that build strings from other values.

[Back to contents](#contents)

### join

```declaration
string join(const array<string>&in parts, const string&in separator)
```

Joins the parts of an array of strings, with the separator between each two. [array.join](array.md#arrayjoin) does the same as a method.

- Parameters:
  - `parts`: the strings to join.
  - `separator`: the text between them.
- Returns: the joined text; `""` for an empty array.
- Errors: `out of memory`.

```angelscript
void main()
{
array<string> names = {"Ada", "Linus", "Grace"};
string line = join(names, ", "); // "Ada, Linus, Grace"
}
```

[Back to contents](#contents)

### format

```declaration
string format(const string&in format, const ?&in...)
```

Builds text from a pattern: each `{}` in the pattern is replaced by the next argument after the pattern. Any number of arguments can follow.

- Strings are inserted as they are. Numbers and bools are written as the [string constructors](#string-constructors) write them. An enum value is written as its number, a null handle as `null`, and any other object as the name of its type.
- `{{` writes `{` and `}}` writes `}`. A `{}` with no argument left stays `{}`, and any other brace stays as it is.
- Parameters:
  - `format`: the pattern.
  - the values to insert, in order.
- Returns: the text.
- Errors: `out of memory`.

```angelscript
void main()
{
string name = "Ada";
int score = 1200;
string line = format("{} scored {} points", name, score); // "Ada scored 1200 points"
string braces = format("{{}} and {}", 1.5); // "{} and 1.5"
}
```

[Back to contents](#contents)
