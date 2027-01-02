# Classes

What happens when your script makes an object of a class: in which order its members get their values, and what an assignment in the constructor does. Also the order in which global variables get their values. Part of the [Zodiac reference](index.md).

## Contents

- [The order in which members are made](#the-order-in-which-members-are-made)
- [Classes with a base class](#classes-with-a-base-class)
- [Objects that are made twice](#objects-that-are-made-twice)
- [Members that only the constructor can make](#members-that-only-the-constructor-can-make)
- [The order in which global variables are made](#the-order-in-which-global-variables-are-made)

## The order in which members are made

Every member starts as you declare it, before the code of the constructor runs. First come the members you declare without a value: numbers are `0`, strings and arrays are empty, handles are `null`, and an object is made with its constructor that takes nothing. Then the members you declare with a value get it, from top to bottom.

So the constructor can use every member from its first line on, and an assignment there is the same as anywhere else. It can stand in a loop or in one path of an `if`, and the constructor can return before it. Only a constructor that calls `super(...)` itself has to do so before any `return`, see [Classes with a base class](#classes-with-a-base-class).

```angelscript
class player
{
string name = "nobody";
int health = 100;
array<string> items;
player(const string&in new_name, bool strong)
{
if(new_name == "") return; // The player stays "nobody", with 100 health.
name = new_name;
items.insert_last("sword");
if(strong) health += 50;
}
}
void main()
{
player hero("Ada", true);
int health = hero.health; // 150
player other("", true);
string name = other.name; // "nobody"
}
```

A value can use the members declared with a value above it, and all members without one. A member further down that is declared with a value is not there yet: a number is still `0`, and using a string, an array or another object throws `Null pointer access`.

[Back to contents](#contents)

## Classes with a base class

When a class inherits from another one, the order is:

- First, the members of your class that you declare without a value.
- Second, the constructor of the base class, with everything in it.
- Third, the members of your class that you declare with a value. The value can use the members of the base class.
- Last, the code of your constructor.

If your constructor calls `super(...)` itself, its code runs up to that call, then the constructor of the base class, and the members with a value get it right after the call:

```angelscript
class creature
{
int health = 10;
creature(int new_health)
{
health = new_health;
}
}
class wolf : creature
{
int speed;
int strength = health * 2; // Runs right after super(30).
wolf()
{
speed = 5; // Has no value in its declaration, so it can be used before super.
super(30);
strength += 1;
}
}
void main()
{
wolf grey;
int strength = grey.strength; // 61
}
```

The call is a statement of its own. As a part of another one, such as `int size = measure(super(30));`, it does not compile, and the message is `The call to super() must be a statement of its own, not a part of another one`.

No `return` can come before the call, as the object would be left without the members of the base class. The script does not compile then, and the message is `The constructor cannot return before the call to super(), which makes the members of the base class`. Call `super(...)` first, then return:

```angelscript
class creature
{
int health;
creature(int new_health) { health = new_health; }
}
class ghost : creature
{
string name = "ghost";
ghost(int new_health, const string&in new_name)
{
super(new_health); // First the call...
if(new_name == "") return; // ...then the return. The ghost keeps its name.
name = new_name;
}
}
void main()
{
ghost nameless(5, "");
string name = nameless.name; // "ghost"
}
```

Before the call you cannot use a member that is declared with a value, as it would get that value afterwards. The script does not compile then, and the message is `The member 'strength' is used before the call to super(), but only gets the value it is declared with after that call`. Move the line behind the call, or declare the member without a value. The compiler does not see what a method, or code that got a handle to `this`, does before the call: what it puts into such a member is replaced by the value from the declaration.

When `super(...)` or one of its arguments throws and your constructor catches that, the object is made all the same. It has the members of the base class only as far as that constructor came, none when it was an argument, and no values from behind the call: numbers are `0`, and using a string, an array or another object that is missing throws `Null pointer access`. So do not put the call into a `try`. Let the exception leave the constructor, and catch it where the object is made.

When the constructor of the base class calls a method that your class overrides, the members with a value do not have it yet: numbers are `0`, and a string, an array or another object throws `Null pointer access`. Members without a value can be used.

[Back to contents](#contents)

## Objects that are made twice

As a member starts as it is declared, `m = part(5);` in a constructor makes two objects: first the one the member starts with, then `part(5)`, which is copied into it and destroyed. Mostly that does not matter. It does when making a `part` is slow, or when its constructor does something else, such as counting the parts.

To make the object only once, do one of these:

- Write the value in the declaration: `part m = part(5);`.
- When only the constructor knows the value, use a handle. It starts as `null`, and `@m = part(size);` makes the one object.

```angelscript
int made = 0;
class part
{
int size;
part(int new_size = 0)
{
size = new_size;
made++;
}
}
class copied
{
part m;
copied(int size) { m = part(size); }
}
class declared
{
part m = part(5);
}
class with_handle
{
part@ m;
with_handle(int size) { @m = part(size); }
}
void main()
{
copied a(5);
int for_copied = made; // 2
made = 0;
declared b;
int for_declared = made; // 1
made = 0;
with_handle c(5);
int for_handle = made; // 1
}
```

Two objects cannot each start with a new object of the other's class, as that would never end. Let one of them have a handle to the other, which starts as `null`. The same goes for a constructor that takes nothing and makes an object of the class that it is a member of.

[Back to contents](#contents)

## Members that only the constructor can make

Two kinds of members cannot start before the constructor:

- An object that you declare without a value, when your class cannot call a constructor of its class without arguments: there is none, or it is `private`, or it is `protected` and your class does not inherit from that class.
- An object that your class cannot assign another one to. Its `opAssign` is deleted, `private`, or `protected` in a class that yours does not inherit from, or its class has one only for another type, such as `opAssign(int)`. A class without an `opAssign` of its own is also such a class when its base class or one of its members is, and so is an array of such objects. The member does start as it is declared when the constructor does not assign it.

The first assignment in the constructor makes such a member, and it is made once. Assign an object of the class, as in `motor = engine(200);`, and not just what its constructor takes, as in `motor = 200;`. Therefore the assignment has to be reached on every way through the constructor: not in a loop or a `switch`, in both paths of an `if` or in none, and before any `return`. Otherwise the script does not compile. Before the assignment the member is not there, and a method that uses it throws `Null pointer access`.

```angelscript
class engine
{
int power;
engine(int new_power) { power = new_power; }
}
class car
{
engine motor; // An engine needs a power, so only the constructor can make it.
car(bool fast)
{
if(fast) motor = engine(200);
else motor = engine(90);
}
}
void main()
{
car racer(true);
int power = racer.motor.power; // 200
}
```

What happens to an object when its constructor throws is told in [When objects go](loop.md#when-objects-go).

[Back to contents](#contents)

## The order in which global variables are made

Global variables get their first values before `main()` starts, and not simply from top to bottom:

- First come the numbers, `bool` values and enum values.
- Then come all others, such as strings, arrays, dictionaries, handles and objects. A string above a number is therefore still made after it.
- Within each of the two groups they go from top to bottom. A value that names another variable directly, as in `string save_file = folder + "save.txt";`, waits until that one is there, even when it stands further down.

Zodiac does not look into the functions that a value calls. When such a function uses a variable that is not there yet, a number in it is usually still `0`, and a string, an array or another object throws `Null pointer access`. So this script does not start, although `save_name` stands above `level`:

```text
string save_name = "save.txt";
int level = first_level();
int first_level()
{
return save_name.length();
}
```

The report names the variable and the line in the function:

```text
main.zs:2:5: error: Failed to initialize global variable 'level'
main.zs:5: runtime error: Null pointer access
```

Give the variable a simple value, or none, and call the function at the start of `main()`. All global variables are there by then:

```angelscript
string save_name = "save.txt";
int level = 0;
int first_level()
{
return save_name.length();
}
void main()
{
level = first_level();
int now = level; // 8
}
```

[Back to contents](#contents)
