# Maths

The maths functions and constants: absolute values, smallest and largest, clamping, rounding, powers, logarithms and trigonometry. Angles are in radians. Part of the [Zodiac reference](index.md).

## Contents

- [About the maths functions](#about-the-maths-functions)
- [Absolute value, minimum, maximum and clamp](#absolute-value-minimum-maximum-and-clamp)
  - [abs](#abs)
  - [min](#min)
  - [max](#max)
  - [clamp](#clamp)
- [Rounding](#rounding)
  - [floor](#floor)
  - [ceil](#ceil)
  - [round](#round)
  - [trunc](#trunc)
- [Powers and logarithms](#powers-and-logarithms)
  - [sqrt](#sqrt)
  - [pow](#pow)
  - [exp](#exp)
  - [log](#log)
  - [log10](#log10)
  - [hypot](#hypot)
  - [fmod](#fmod)
- [Trigonometry](#trigonometry)
  - [sin](#sin)
  - [cos](#cos)
  - [tan](#tan)
  - [asin](#asin)
  - [acos](#acos)
  - [atan](#atan)
  - [atan2](#atan2)
- [Constants](#constants)
  - [PI](#pi)
  - [TAU](#tau)
  - [E](#e)

## About the maths functions

`abs`, `min`, `max` and `clamp` come for `int`, `int64`, `float` and `double`; every other function takes and returns `double`. Mixing types in one call, such as `min(3, 4.5)`, can be ambiguous: write both arguments with one type.

Only two functions throw: `abs` of the smallest integer, and `clamp` with its bounds the wrong way round. Every other function returns a result for any input: a value outside a function's domain, such as `sqrt(-1)` or `log(0)`, gives `NaN` or an infinity, as the C library does.

[Back to contents](#contents)

## Absolute value, minimum, maximum and clamp

These four keep the type of their arguments.

[Back to contents](#contents)

### abs

```declaration
int abs(int)
int64 abs(int64)
float abs(float)
double abs(double)
```

The absolute value: the number without its sign.

- Parameters: the number.
- Returns: its absolute value.
- Errors: `integer overflow` for the smallest `int` (-2147483648) or `int64`, whose absolute value does not fit.

```angelscript
void main()
{
int distance = abs(-7); // 7
double drift = abs(-0.25); // 0.25
}
```

[Back to contents](#contents)

### min

```declaration
int min(int, int)
int64 min(int64, int64)
float min(float, float)
double min(double, double)
```

The smaller of two numbers. When they are equal, or when either is `NaN`, the first one is returned.

- Parameters: the two numbers.
- Returns: the smaller one.

```angelscript
void main()
{
int lives = min(5, 3); // 3
}
```

[Back to contents](#contents)

### max

```declaration
int max(int, int)
int64 max(int64, int64)
float max(float, float)
double max(double, double)
```

The larger of two numbers. When they are equal, or when either is `NaN`, the first one is returned.

- Parameters: the two numbers.
- Returns: the larger one.

```angelscript
void main()
{
int health = max(-4, 0); // 0
}
```

[Back to contents](#contents)

### clamp

```declaration
int clamp(int, int, int)
int64 clamp(int64, int64, int64)
float clamp(float, float, float)
double clamp(double, double, double)
```

Keeps a number inside a range: `clamp(x, low, high)` is `low` when `x` is below it, `high` when `x` is above it, and `x` otherwise.

- Parameters: `x`, then the lowest and the highest value allowed.
- Returns: the clamped number.
- Errors: `clamp: low is greater than high` when the bounds are the wrong way round. A `NaN` bound never throws.

```angelscript
void main()
{
double volume = clamp(1.4, 0.0, 1.0); // 1.0
int position = clamp(-2, 0, 9); // 0
}
```

[Back to contents](#contents)

## Rounding

Rounding to whole numbers, or to decimal places with `round`. Each returns a `double`; convert it with `int(...)` when you need an integer.

[Back to contents](#contents)

### floor

```declaration
double floor(double)
```

The largest whole number not above `x`: rounds toward minus infinity.

- Returns: the rounded number. `NaN` and the infinities come back unchanged.

```angelscript
void main()
{
double a = floor(2.7); // 2
double b = floor(-2.2); // -3
}
```

[Back to contents](#contents)

### ceil

```declaration
double ceil(double)
```

The smallest whole number not below `x`: rounds toward plus infinity.

- Returns: the rounded number.

```angelscript
void main()
{
double pages = ceil(10 / 3.0); // 4
}
```

[Back to contents](#contents)

### round

```declaration
double round(double)
double round(double, int)
```

Rounds to the nearest whole number, or to a number of decimal places. Halves round away from zero, as in BGT: `round(2.5)` is 3 and `round(-2.5)` is -3.

With decimal places, the number is rounded as it is written in decimal (its shortest decimal text), so the binary representation never shows: `round(2.675, 2)` is 2.68. Negative places round to tens, hundreds and so on. `NaN` and the infinities come back unchanged, and so does the number for 17 places or more.

- Parameters: the number, and the decimal places to keep.
- Returns: the rounded number.

```angelscript
void main()
{
double whole = round(2.5); // 3
double money = round(2.675, 2); // 2.68
double hundreds = round(1234.0, -2); // 1200
}
```

[Back to contents](#contents)

### trunc

```declaration
double trunc(double)
```

Drops the fraction: rounds toward zero.

- Returns: the whole part.

```angelscript
void main()
{
double a = trunc(2.9); // 2
double b = trunc(-2.9); // -2
}
```

[Back to contents](#contents)

## Powers and logarithms

Square roots, powers, logarithms, distances and remainders.

[Back to contents](#contents)

### sqrt

```declaration
double sqrt(double)
```

The square root.

- Returns: the root; `NaN` for a negative number.

```angelscript
void main()
{
double side = sqrt(16); // 4
}
```

[Back to contents](#contents)

### pow

```declaration
double pow(double, double)
```

`x` to the power `y`.

- Returns: the power.

```angelscript
void main()
{
double area = pow(3, 2); // 9
double half_life = pow(0.5, 3); // 0.125
}
```

[Back to contents](#contents)

### exp

```declaration
double exp(double)
```

`E` to the power `x`.

- Returns: the power.

```angelscript
void main()
{
double growth = exp(1); // 2.718281828459045
}
```

[Back to contents](#contents)

### log

```declaration
double log(double)
```

The natural logarithm (base `E`).

- Returns: the logarithm; minus infinity for 0, `NaN` for a negative number.

```angelscript
void main()
{
double one = log(E); // 1
}
```

[Back to contents](#contents)

### log10

```declaration
double log10(double)
```

The logarithm to base 10. To turn a volume ratio into decibels, write `20 * log10(ratio)`.

- Returns: the logarithm.

```angelscript
void main()
{
double decibels = 20 * log10(0.5); // about -6.02
}
```

[Back to contents](#contents)

### hypot

```declaration
double hypot(double, double)
```

The length of the hypotenuse, `sqrt(x * x + y * y)`, without overflow for large numbers: the distance between two points.

- Returns: the distance.

```angelscript
void main()
{
double player_x = 1;
double player_y = 2;
double enemy_x = 4;
double enemy_y = 6;
double distance = hypot(enemy_x - player_x, enemy_y - player_y); // 5
}
```

[Back to contents](#contents)

### fmod

```declaration
double fmod(double, double)
```

The remainder of `x / y`, with the sign of `x`.

- Returns: the remainder; `NaN` when `y` is 0.

```angelscript
void main()
{
double angle = fmod(370, 360); // 10
double negative = fmod(-7, 3); // -1
}
```

[Back to contents](#contents)

## Trigonometry

Angles are in radians: multiply degrees by `PI / 180`.

[Back to contents](#contents)

### sin

```declaration
double sin(double)
```

The sine of an angle.

- Returns: -1 to 1.

```angelscript
void main()
{
double up = sin(PI / 2); // 1
}
```

[Back to contents](#contents)

### cos

```declaration
double cos(double)
```

The cosine of an angle. With [sin](#sin) it turns an angle into a direction: `x = cos(a)`, `y = sin(a)`.

- Returns: -1 to 1.

```angelscript
void main()
{
double facing = 90 * PI / 180;
double step_x = cos(facing); // about 0
double step_y = sin(facing); // 1
}
```

[Back to contents](#contents)

### tan

```declaration
double tan(double)
```

The tangent of an angle.

- Returns: the tangent.

```angelscript
void main()
{
double slope = tan(PI / 4); // about 1
}
```

[Back to contents](#contents)

### asin

```declaration
double asin(double)
```

The angle whose sine is `x`.

- Returns: -PI/2 to PI/2; `NaN` outside -1 to 1.

```angelscript
void main()
{
double angle = asin(1); // PI / 2
}
```

[Back to contents](#contents)

### acos

```declaration
double acos(double)
```

The angle whose cosine is `x`.

- Returns: 0 to PI; `NaN` outside -1 to 1.

```angelscript
void main()
{
double angle = acos(-1); // PI
}
```

[Back to contents](#contents)

### atan

```declaration
double atan(double)
```

The angle whose tangent is `x`.

- Returns: -PI/2 to PI/2.

```angelscript
void main()
{
double angle = atan(1); // PI / 4
}
```

[Back to contents](#contents)

### atan2

```declaration
double atan2(double, double)
```

The angle of the direction from the origin to the point (`x`, `y`); note that `y` comes first. It works in every quarter of the circle, so it is the way to find where one thing lies from another.

- Parameters: `y`, then `x`.
- Returns: -PI to PI.

```angelscript
void main()
{
double dx = -1;
double dy = 0;
double angle = atan2(dy, dx); // PI: straight to the left
double degrees = angle * 180 / PI; // 180
}
```

[Back to contents](#contents)

## Constants

Read-only `double` values.

[Back to contents](#contents)

### PI

```declaration
const double PI
```

Pi, 3.141592653589793: half a turn in radians.

```angelscript
void main()
{
double circumference = 2 * PI * 5;
}
```

[Back to contents](#contents)

### TAU

```declaration
const double TAU
```

Tau, 2 times pi, 6.283185307179586: a whole turn in radians.

```angelscript
void main()
{
double quarter_turn = TAU / 4;
}
```

[Back to contents](#contents)

### E

```declaration
const double E
```

Euler's number, 2.718281828459045, the base of [log](#log) and [exp](#exp).

```angelscript
void main()
{
double one = log(E); // 1
}
```

[Back to contents](#contents)
