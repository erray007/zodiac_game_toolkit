# dictionary

A `dictionary` maps string keys to values of any type, and keeps its keys in the order they were added, which suits inventories and menus. `dictionary_value` is what `d[key]` gives. Part of the [Zodiac reference](index.md).

## Contents

- [About dictionaries](#about-dictionaries)
  - [class dictionary](#class-dictionary)
  - [dictionary factory](#dictionary-factory)
  - [dictionary initializer list](#dictionary-initializer-list)
  - [dictionary assignment](#dictionary-assignment)
- [Storing and reading values](#storing-and-reading-values)
  - [dictionary.set](#dictionaryset)
  - [dictionary.get](#dictionaryget)
  - [dictionary indexing](#dictionary-indexing)
  - [dictionary.exists](#dictionaryexists)
  - [dictionary.remove](#dictionaryremove)
  - [dictionary.clear](#dictionaryclear)
  - [dictionary.length](#dictionarylength)
  - [dictionary.empty](#dictionaryempty)
  - [dictionary.keys](#dictionarykeys)
- [The order of the keys](#the-order-of-the-keys)
  - [dictionary.index_of](#dictionaryindex_of)
  - [dictionary.key_at](#dictionarykey_at)
  - [dictionary.move_by](#dictionarymove_by)
  - [dictionary.move](#dictionarymove)
- [Saving a dictionary as text](#saving-a-dictionary-as-text)
  - [dictionary.serialize](#dictionaryserialize)
  - [dictionary.deserialize](#dictionarydeserialize)
- [dictionary_value](#dictionary_value)
  - [class dictionary_value](#class-dictionary_value)
  - [dictionary_value constructor](#dictionary_value-constructor)
  - [dictionary_value assignment](#dictionary_value-assignment)
  - [dictionary_value handle assignment](#dictionary_value-handle-assignment)
  - [dictionary_value conversion](#dictionary_value-conversion)

## About dictionaries

How values are stored:

- Every integer type and every enum is stored as `int64`; `float` and `double` as `double`; `bool` as `bool`.
- An object is stored as its own copy, and a handle as a handle to the same object (a null handle included).
- A key made by `d[key]` before anything is stored has an empty value.

Reading converts between all the number types and `bool`: integers wrap, doubles are cut toward zero and saturate, and `NaN` reads as 0. An object reads only into the same type, or into a handle of a type it can be cast to. Nothing else converts.

Lookups, insertions and removals take the same short time however many keys a dictionary holds, also with keys chosen by players or read from save files to collide. A dictionary holds at most 2^30 keys. Running out of memory throws `out of memory`.

Many threads may read one dictionary that no thread changes.

[Back to contents](#contents)

### class dictionary

```declaration
class dictionary
```

The dictionary type. It is a reference type: `dictionary@ other = d;` is a second handle to the same dictionary, while `=` between dictionaries copies the content.

```angelscript
void main()
{
dictionary stats;
stats.set("health", 100);
dictionary@ same = stats;
same.set("health", 50);
int64 health = 0;
stats.get("health", health); // 50
}
```

[Back to contents](#contents)

### dictionary factory

```declaration
dictionary@ dictionary()
```

Makes an empty dictionary.

- Returns: a handle to it.

```angelscript
void main()
{
dictionary@ settings = dictionary();
bool none = settings.empty(); // true
}
```

[Back to contents](#contents)

### dictionary initializer list

```declaration
dictionary = { repeat { string, ? } }
```

A dictionary written as a list of `{key, value}` pairs. A key written twice keeps its first position and its last value.

- Errors: `out of memory`.

```angelscript
void main()
{
dictionary player = {{"name", "Ada"}, {"level", 3}, {"alive", true}};
string name;
player.get("name", name); // "Ada"
}
```

[Back to contents](#contents)

### dictionary assignment

```declaration
dictionary& dictionary::opAssign(const dictionary&in other)
```

`a = b` replaces the content of `a` with a copy of every key and value of `b`, in `b`'s order.

- Parameters: `other`, the dictionary to copy.
- Returns: the dictionary itself.
- Errors: `cannot copy a value of type <type>` for an object value that cannot be copied; `out of memory`. On an error nothing changes.

```angelscript
void main()
{
dictionary saved = {{"level", 2}};
dictionary current;
current = saved;
current.set("level", 3);
int64 old_level = 0;
saved.get("level", old_level); // 2
}
```

[Back to contents](#contents)

## Storing and reading values

Adding, reading, testing and removing keys.

[Back to contents](#contents)

### dictionary.set

```declaration
void dictionary::set(const string&in key, const ?&in value)
void dictionary::set(const string&in key, const int64&in value)
void dictionary::set(const string&in key, const double&in value)
```

Stores a value under a key. A new key goes to the end of the order; an existing key keeps its place and gets the new value.

- Parameters:
  - `key`: any string, the empty one included.
  - `value`: the value, stored as [About dictionaries](#about-dictionaries) says.
- Errors: `cannot store a value of type <type>`; `cannot copy a value of type <type>`; `out of memory`.

```angelscript
void main()
{
dictionary inventory;
inventory.set("arrows", 20);
inventory.set("weight", 4.5);
inventory.set("owner", "Ada");
}
```

[Back to contents](#contents)

### dictionary.get

```declaration
bool dictionary::get(const string&in key, ?&out value) const
bool dictionary::get(const string&in key, int64&out value) const
bool dictionary::get(const string&in key, double&out value) const
```

Reads the value of a key into a variable, converting it as [About dictionaries](#about-dictionaries) says.

- Parameters:
  - `key`: the key.
  - `value`: the variable that receives the value.
- Returns: true when the key exists and its value converts to the variable's type. Otherwise false: then give the variable a value of your own, since its value is not one the dictionary held (AngelScript resets an object variable, such as a string, to its default).

```angelscript
void main()
{
dictionary inventory = {{"arrows", 20}};
int arrows = 0;
if(!inventory.get("arrows", arrows))
{
arrows = 10;
}
string text;
bool found = inventory.get("arrows", text); // false, and text is "": a number does not read as a string
}
```

[Back to contents](#contents)

### dictionary indexing

```declaration
dictionary_value& dictionary::opIndex(const string&in key)
const dictionary_value& dictionary::opIndex(const string&in key) const
```

`d[key]` is the value of a key, to assign to or to convert. On a dictionary you may change, a missing key is added with an empty value; on a `const` dictionary, a missing key throws. Read a value with a conversion: `int64(d[key])`, `string(d[key])` or `cast<T>(d[key])`; see [dictionary_value](#dictionary_value).

- Parameters: `key`, the key.
- Returns: the value.
- Errors: `key "<key>" not found` on a const dictionary (the key cut to 64 characters followed by `...` when longer, control characters escaped).

```angelscript
void main()
{
dictionary scores;
scores["Ada"] = 10;
scores["Ada"] = int64(scores["Ada"]) + 5;
int64 ada = int64(scores["Ada"]); // 15
}
```

[Back to contents](#contents)

### dictionary.exists

```declaration
bool dictionary::exists(const string&in key) const
```

Whether the key is in the dictionary.

- Parameters: `key`, the key.
- Returns: true when it is.

```angelscript
void main()
{
dictionary doors = {{"red", true}};
bool has_blue = doors.exists("blue"); // false
}
```

[Back to contents](#contents)

### dictionary.remove

```declaration
bool dictionary::remove(const string&in key)
```

Removes a key and its value. The other keys keep their order.

- Parameters: `key`, the key.
- Returns: true when the key was there.

```angelscript
void main()
{
dictionary effects = {{"poison", 3}};
bool removed = effects.remove("poison"); // true
bool again = effects.remove("poison"); // false
}
```

[Back to contents](#contents)

### dictionary.clear

```declaration
void dictionary::clear()
```

Removes every key. The memory is kept for the keys added next.

```angelscript
void main()
{
dictionary cache = {{"a", 1}};
cache.clear();
int left = cache.length(); // 0
}
```

[Back to contents](#contents)

### dictionary.length

```declaration
int dictionary::length() const
```

The number of keys.

- Returns: the count.

```angelscript
void main()
{
dictionary menu = {{"Start", 1}, {"Quit", 2}};
int items = menu.length(); // 2
}
```

[Back to contents](#contents)

### dictionary.empty

```declaration
bool dictionary::empty() const
```

Whether the dictionary has no keys.

- Returns: true when it is empty.

```angelscript
void main()
{
dictionary bag;
bool nothing = bag.empty(); // true
}
```

[Back to contents](#contents)

### dictionary.keys

```declaration
array<string>@ dictionary::keys() const
```

Every key, in the dictionary's order.

- Returns: a new array of the keys.
- Errors: `out of memory`.

```angelscript
void main()
{
dictionary menu = {{"Start", 1}, {"Options", 2}, {"Quit", 3}};
array<string>@ names = menu.keys(); // "Start", "Options", "Quit"
}
```

[Back to contents](#contents)

## The order of the keys

Positions count from 0 in the order of [dictionary.keys](#dictionarykeys). A new key joins at the end; removing a key, or storing a new value under an existing one, keeps the order of the others. These methods never run script code and never allocate memory.

[Back to contents](#contents)

### dictionary.index_of

```declaration
int dictionary::index_of(const string&in key) const
```

The position of a key. Keys near either end are found at once; a key in the middle takes a number of steps up to half the length.

- Parameters: `key`, the key.
- Returns: its position, or -1 when it is missing.

```angelscript
void main()
{
dictionary menu = {{"Start", 1}, {"Options", 2}, {"Quit", 3}};
int quit = menu.index_of("Quit"); // 2
}
```

[Back to contents](#contents)

### dictionary.key_at

```declaration
string dictionary::key_at(int index) const
```

The key at a position, so a menu can be walked by index. Positions near either end are found at once.

- Parameters: `index`, 0 to `length() - 1`.
- Returns: the key.
- Errors: `index out of range`.

```angelscript
void main()
{
dictionary menu = {{"Start", 1}, {"Quit", 2}};
for(int i = 0; i < menu.length(); i++)
{
string item = menu.key_at(i);
}
}
```

[Back to contents](#contents)

### dictionary.move_by

```declaration
bool dictionary::move_by(const string&in key, int delta)
```

Moves a key `delta` places: a negative delta moves it toward the front. Moving one place is instant.

- Parameters:
  - `key`: the key.
  - `delta`: how many places to move it.
- Returns: true when it moved; false, changing nothing, when the key is missing, `delta` is 0, or the move would pass either end.

```angelscript
void main()
{
dictionary bag = {{"sword", 1}, {"shield", 1}, {"potion", 3}};
bag.move_by("potion", -2); // potion, sword, shield
bool moved = bag.move_by("potion", -1); // false: it is first already
}
```

[Back to contents](#contents)

### dictionary.move

```declaration
bool dictionary::move(const string&in key, int index)
```

Moves a key so that it ends up at a position.

- Parameters:
  - `key`: the key.
  - `index`: its new position, 0 to `length() - 1`.
- Returns: true when the key is at `index` afterwards (also when it was there already); false, changing nothing, when the key is missing or `index` is out of range.

```angelscript
void main()
{
dictionary bag = {{"sword", 1}, {"shield", 1}, {"potion", 3}};
bag.move("sword", 2); // shield, potion, sword
string first = bag.key_at(0); // "shield"
}
```

[Back to contents](#contents)

## Saving a dictionary as text

A dictionary can be turned into text and read back, for save files and settings. Combine it with [write_file and read_file](files.md#write_file).

[Back to contents](#contents)

### dictionary.serialize

```declaration
string dictionary::serialize() const
```

The dictionary as UTF-8 text, in the order of its keys. The first line is `zodiac-dictionary 1`; then each key gets a line `<tag> "<key>" <value>`, every line ending with a line break:

- Tags: `none` (an empty value, no value text), `bool` (`true` or `false`), `int64` (a decimal number), `double` (the shortest text that reads back the same, or `inf`, `-inf`, `nan`), `string` (quoted text), `dictionary` (a count, followed by that many key lines, or `null`), and `array<T>` (a count, followed by that many lines each holding one element, or `null`).
- Arrays may hold `bool`, any integer type, `float`, `double`, `string`, `dictionary@` or `dictionary`.
- In quoted text, `\"`, `\\`, `\n`, `\r` and `\t` stand for those characters, and other bytes below 32 and 127 are written `\xHH`. Bytes from 128 on are kept, so non-English text stays readable.
- Nested dictionaries and arrays may be at most 100 levels deep.
- Returns: the text.
- Errors: `cannot serialize "<key>": unsupported type <type>` for any other value (the innermost key is named; `<type>` as you would write it, such as `array<item@>`); `cannot serialize "<key>": the dictionary contains itself`; `cannot serialize "<key>": nested too deeply`.

```angelscript
void main()
{
dictionary save = {{"name", "Ada"}, {"level", 3}};
string text = save.serialize();
// text is:
// zodiac-dictionary 1
// string "name" "Ada"
// int64 "level" 3
}
```

[Back to contents](#contents)

### dictionary.deserialize

```declaration
bool dictionary::deserialize(const string&in text)
```

Replaces the content with what `text` holds, in the format [dictionary.serialize](#dictionaryserialize) writes. Lines may also end with `\r\n`, and the last line needs no line end. Nested dictionaries and arrays come back as handles.

- Parameters: `text`, the saved text.
- Returns: true when the text was read. False, leaving the dictionary unchanged, for any malformed text: an unknown tag or escape, a bad number, a key given twice at one level, a wrong count, text after the end, or nesting deeper than 100 levels.

```angelscript
void main()
{
dictionary original = {{"volume", 0.75}};
dictionary loaded;
if(loaded.deserialize(original.serialize()))
{
double volume = 0;
loaded.get("volume", volume); // 0.75
}
}
```

[Back to contents](#contents)

## dictionary_value

What `d[key]` gives: one value of a dictionary. You assign to it and convert it; you do not keep it in a variable of your own.

[Back to contents](#contents)

### class dictionary_value

```declaration
class dictionary_value
```

The type of one dictionary value. A reference to it stays valid for the life of its dictionary, even after the key is removed; a value written through it after the key was removed is simply lost.

```angelscript
void main()
{
dictionary d;
d["hits"] = 1;
int64 hits = int64(d["hits"]); // 1
}
```

[Back to contents](#contents)

### dictionary_value constructor

```declaration
dictionary_value::dictionary_value()
```

An empty value. Scripts get values from `d[key]`; the constructor exists so that the engine can make one.

```angelscript
void main()
{
dictionary_value nothing;
dictionary d;
d["empty"] = nothing;
bool exists = d.exists("empty"); // true
}
```

[Back to contents](#contents)

### dictionary_value assignment

```declaration
dictionary_value& dictionary_value::opAssign(const dictionary_value&in)
dictionary_value& dictionary_value::opAssign(const ?&in)
dictionary_value& dictionary_value::opAssign(int64)
dictionary_value& dictionary_value::opAssign(double)
```

`d[key] = value` stores a value, as [dictionary.set](#dictionaryset) does. Assigning another `dictionary_value` stores its content.

- Returns: the value itself.
- Errors: `cannot store a value of type <type>`; `cannot copy a value of type <type>`; `out of memory`.

```angelscript
void main()
{
dictionary d;
d["name"] = "Ada";
d["speed"] = 1.5;
d["copy"] = d["name"];
}
```

[Back to contents](#contents)

### dictionary_value handle assignment

```declaration
dictionary_value& dictionary_value::opHndlAssign(const ?&in)
dictionary_value& dictionary_value::opHndlAssign(const dictionary_value&in)
```

`@d[key] = handle` stores a handle to an object, so the dictionary refers to the same object instead of a copy.

- Returns: the value itself.

```angelscript
class enemy
{
int health = 10;
}
void main()
{
enemy boss;
dictionary d;
@d["boss"] = boss;
enemy@ found = cast<enemy>(d["boss"]);
found.health = 5;
int now = boss.health; // 5: the same object
}
```

[Back to contents](#contents)

### dictionary_value conversion

```declaration
void dictionary_value::opConv(?&out) const
void dictionary_value::opCast(?&out) const
int64 dictionary_value::opConv() const
double dictionary_value::opConv() const
```

Reading a value: write the type you want, `int64(d[key])`, `double(d[key])`, `string(d[key])`, or `cast<T>(d[key])` for a handle. A value that does not convert leaves the default of the type: 0, `""`, or null.

- Returns: the converted value.

```angelscript
void main()
{
dictionary d = {{"level", 4}, {"name", "Ada"}};
int64 level = int64(d["level"]); // 4
double as_double = double(d["level"]); // 4.0
string name = string(d["name"]); // "Ada"
string nothing = string(d["level"]); // "": a number is not a string
}
```

[Back to contents](#contents)
