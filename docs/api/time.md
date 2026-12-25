# Time

Measuring time with `ticks` and `timer`, and working with calendar dates and clock times with `date_time`. Part of the [Zodiac reference](index.md).

## Contents

- [About time](#about-time)
- [Time since the game started](#time-since-the-game-started)
  - [ticks](#ticks)
  - [ticks_us](#ticks_us)
- [timer](#timer)
  - [class timer](#class-timer)
  - [timer constructor](#timer-constructor)
  - [timer.elapsed](#timerelapsed)
  - [timer.elapsed_seconds](#timerelapsed_seconds)
  - [timer.running](#timerrunning)
  - [timer.restart](#timerrestart)
  - [timer.pause](#timerpause)
  - [timer.resume](#timerresume)
  - [timer.set](#timerset)
- [date_time](#date_time)
  - [class date_time](#class-date_time)
  - [date_time constructors](#date_time-constructors)
  - [date_time::now](#date_timenow)
  - [date_time::utc_now](#date_timeutc_now)
  - [date_time parts](#date_time-parts)
  - [date_time.weekday](#date_timeweekday)
  - [date_time.day_of_year](#date_timeday_of_year)
  - [date_time.to_string](#date_timeto_string)
  - [date_time arithmetic](#date_time-arithmetic)
  - [date_time difference](#date_time-difference)
  - [date_time comparison](#date_time-comparison)

## About time

Use `ticks` or a `timer` to measure how long something takes; to wait, use [wait](loop.md#wait). They count from a clock that only ever moves forward: changing the computer's clock, or a daylight saving change, never moves them. They keep counting while the computer sleeps.

Use `date_time` for calendar dates and the time of day, such as a save file's date. Never measure durations with `date_time::now()`: the wall clock jumps when its owner or the system changes it.

`timer` and `date_time` objects belong to one thread at a time.

[Back to contents](#contents)

## Time since the game started

Milliseconds or microseconds since the game started.

[Back to contents](#contents)

### ticks

```declaration
int64 ticks()
```

The milliseconds since the game started. It starts near 0 and never decreases.

- Returns: the milliseconds.

```angelscript
void main()
{
int64 start = ticks();
double sum = 0;
for(int i = 1; i <= 1000; i++)
{
sum += sqrt(i);
}
int64 took = ticks() - start; // a few milliseconds at most
}
```

[Back to contents](#contents)

### ticks_us

```declaration
int64 ticks_us()
```

The microseconds since the game started, for timing that needs more precision than milliseconds.

- Returns: the microseconds.

```angelscript
void main()
{
int64 start = ticks_us();
string text = "-".repeat(1000);
int64 took_us = ticks_us() - start;
}
```

[Back to contents](#contents)

## timer

A stopwatch that starts running when it is made, and can be paused, resumed and set.

[Back to contents](#contents)

### class timer

```declaration
class timer
```

The stopwatch type. It is a value: `=` copies it, and the copy counts on from the same point.

```angelscript
void main()
{
timer round_time;
timer copy = round_time;
bool both_running = round_time.running && copy.running; // true
}
```

[Back to contents](#contents)

### timer constructor

```declaration
timer::timer()
```

A new timer at 0 milliseconds, running.

```angelscript
void main()
{
timer reload;
int64 now = reload.elapsed; // 0, or a little more
}
```

[Back to contents](#contents)

### timer.elapsed

```declaration
int64 timer::get_elapsed() const
```

The property `elapsed`: the milliseconds the timer has counted, rounded down. Read it as `t.elapsed`.

- Returns: the milliseconds.

```angelscript
void main()
{
timer cooldown;
bool ready = cooldown.elapsed >= 500; // false right after it started
}
```

[Back to contents](#contents)

### timer.elapsed_seconds

```declaration
double timer::get_elapsed_seconds() const
```

The property `elapsed_seconds`: the time the timer has counted, in seconds with microsecond precision. Read it as `t.elapsed_seconds`.

- Returns: the seconds.

```angelscript
void main()
{
timer race;
double seconds = race.elapsed_seconds; // 0.0 or a little more
}
```

[Back to contents](#contents)

### timer.running

```declaration
bool timer::get_running() const
```

The property `running`: whether the timer is counting (not paused). Read it as `t.running`.

- Returns: true while it runs.

```angelscript
void main()
{
timer clock;
clock.pause();
bool counting = clock.running; // false
}
```

[Back to contents](#contents)

### timer.restart

```declaration
void timer::restart()
```

Sets the timer to 0 and starts it running, paused or not.

```angelscript
void main()
{
timer lap;
lap.pause();
lap.restart();
bool counting = lap.running; // true
}
```

[Back to contents](#contents)

### timer.pause

```declaration
void timer::pause()
```

Stops the timer counting; `elapsed` keeps its value. Pausing a paused timer does nothing.

```angelscript
void main()
{
timer game_clock;
game_clock.pause();
int64 frozen = game_clock.elapsed;
bool same = game_clock.elapsed == frozen; // true while paused
}
```

[Back to contents](#contents)

### timer.resume

```declaration
void timer::resume()
```

Lets a paused timer count on from where it stopped. Resuming a running timer does nothing.

```angelscript
void main()
{
timer game_clock;
game_clock.pause();
game_clock.resume();
bool counting = game_clock.running; // true
}
```

[Back to contents](#contents)

### timer.set

```declaration
void timer::set(int64 ms)
```

Sets the milliseconds the timer has counted, keeping it running or paused. A negative value makes `elapsed` count up from below 0. Values beyond about 146,000 years are cut there.

- Parameters: `ms`, the new elapsed time.

```angelscript
void main()
{
timer countdown;
countdown.set(-3000);
bool waiting = countdown.elapsed < 0; // true for 3 seconds
}
```

[Back to contents](#contents)

## date_time

A calendar date and a clock time, to the millisecond.

[Back to contents](#contents)

### class date_time

```declaration
class date_time
```

A date and a time of day without a time zone, like BGT's dates: what a wall clock and a calendar show. It covers every year of the Gregorian calendar within about 292 million years of 1970, has no leap seconds, and every day is 86,400,000 milliseconds long. It is a value: `=` copies it.

```angelscript
void main()
{
date_time launch(2026, 12, 1, 9, 30);
date_time copy = launch;
bool same = copy == launch; // true
}
```

[Back to contents](#contents)

### date_time constructors

```declaration
date_time::date_time()
date_time::date_time(int year, int month, int day, int hour = 0, int minute = 0, int second = 0, int millisecond = 0)
```

Makes a date and time: without arguments, 1970-01-01 00:00:00.000; otherwise from its parts.

- Parameters: `year` (negative years count before year 1: year 0 is 1 BC); `month` 1 to 12; `day` 1 to the month's length (29 February only in leap years); `hour` 0 to 23; `minute` and `second` 0 to 59; `millisecond` 0 to 999.
- Errors: `invalid date` for a part outside its range.

```angelscript
void main()
{
date_time epoch; // 1970-01-01 00:00:00
date_time leap_day(2024, 2, 29);
try
{
date_time no_such_day(2023, 2, 29);
}
catch
{
string reason = exception_info(); // "invalid date"
}
}
```

[Back to contents](#contents)

### date_time::now

```declaration
date_time date_time::now()
```

The local date and time: what the computer's clock shows, in its time zone. It is a function of the namespace `date_time`: write `date_time::now()`.

- Returns: the local time.

```angelscript
void main()
{
date_time now = date_time::now();
string stamp = now.to_string(); // such as "2026-12-01 14:05:09"
}
```

[Back to contents](#contents)

### date_time::utc_now

```declaration
date_time date_time::utc_now()
```

The date and time in UTC (Coordinated Universal Time), the same everywhere in the world: use it for times you exchange between players or store on a server. `date_time::now() - date_time::utc_now()` is the local time zone's offset from UTC in milliseconds. Never mix the two kinds in arithmetic or comparisons otherwise.

- Returns: the UTC time.

```angelscript
void main()
{
date_time utc = date_time::utc_now();
int64 offset_ms = date_time::now() - utc;
int64 offset_hours = offset_ms / 3600000; // such as 3 in Turkey
}
```

[Back to contents](#contents)

### date_time parts

```declaration
int date_time::year() const
int date_time::month() const
int date_time::day() const
int date_time::hour() const
int date_time::minute() const
int date_time::second() const
int date_time::millisecond() const
```

The parts of the date and time: the year, the month (1 to 12), the day of the month (1 to 31), the hour (0 to 23), the minute and second (0 to 59) and the millisecond (0 to 999).

- Returns: the part.

```angelscript
void main()
{
date_time moment(2026, 7, 15, 18, 45, 30, 250);
int year = moment.year(); // 2026
int month = moment.month(); // 7
int ms = moment.millisecond(); // 250
}
```

[Back to contents](#contents)

### date_time.weekday

```declaration
int date_time::weekday() const
```

The day of the week, from 0 for Monday to 6 for Sunday.

- Returns: the weekday.

```angelscript
void main()
{
array<string> names = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
string day = names[date_time(1970, 1, 1).weekday()]; // "Thursday"
}
```

[Back to contents](#contents)

### date_time.day_of_year

```declaration
int date_time::day_of_year() const
```

The day of the year, from 1 for 1 January to 365, or 366 in a leap year.

- Returns: the day number.

```angelscript
void main()
{
int last = date_time(2024, 12, 31).day_of_year(); // 366
}
```

[Back to contents](#contents)

### date_time.to_string

```declaration
string date_time::to_string(const string&in format = "{yyyy}-{MM}-{dd} {HH}:{mm}:{ss}") const
```

The date and time as text. The format is copied with each of these tokens replaced:

- `{yyyy}`: the year, at least 4 digits, with `-` before a negative year.
- `{yy}`: the last two digits of the year.
- `{MM}`, `{dd}`, `{HH}`, `{mm}`, `{ss}`: the month, day, hour, minute and second, 2 digits each.
- `{M}`, `{d}`, `{H}`: the month, day and hour without a leading zero.
- `{fff}`: the milliseconds, 3 digits.
- `{{` and `}}` write `{` and `}`. Any other brace, or braces around anything else, stay as they are.
- Parameters: `format`, the pattern.
- Returns: the text.
- Errors: `out of memory`.

```angelscript
void main()
{
date_time moment(2026, 3, 9, 7, 5, 2, 40);
string standard = moment.to_string(); // "2026-03-09 07:05:02"
string spoken = moment.to_string("{d}.{M}.{yyyy} at {H}:{mm}"); // "9.3.2026 at 7:05"
string precise = moment.to_string("{HH}:{mm}:{ss}.{fff}"); // "07:05:02.040"
}
```

[Back to contents](#contents)

### date_time arithmetic

```declaration
date_time date_time::opAdd(int64 ms) const
date_time date_time::opSub(int64 ms) const
date_time& date_time::opAddAssign(int64 ms)
date_time& date_time::opSubAssign(int64 ms)
```

`d + ms`, `d - ms`, `d += ms` and `d -= ms` move a date and time by a number of milliseconds. The arithmetic is on the wall clock: adding 24 hours across a daylight saving change gives the same clock time the next day.

- Parameters: `ms`, the milliseconds.
- Returns: the moved date and time (`+=` and `-=` change the date itself).
- Errors: `integer overflow` for a result outside the range of `date_time`.

```angelscript
void main()
{
date_time start(2026, 12, 31, 23, 0);
date_time later = start + 2 * 3600000; // 2027-01-01 01:00
later -= 60000; // 2027-01-01 00:59
}
```

[Back to contents](#contents)

### date_time difference

```declaration
int64 date_time::opSub(const date_time&in other) const
```

`a - b` is the milliseconds from `b` to `a`, negative when `a` is earlier.

- Parameters: `other`, the date to subtract.
- Returns: the milliseconds.
- Errors: `integer overflow` for a difference that does not fit an `int64`.

```angelscript
void main()
{
date_time new_year(2027, 1, 1);
date_time christmas(2026, 12, 25);
int64 days = (new_year - christmas) / 86400000; // 7
}
```

[Back to contents](#contents)

### date_time comparison

```declaration
bool date_time::opEquals(const date_time&in other) const
int date_time::opCmp(const date_time&in other) const
```

`==`, `!=`, `<`, `<=`, `>` and `>=` compare two dates and times; an earlier one is smaller.

- Returns: `opEquals` gives true for the same millisecond; `opCmp` gives -1, 0 or 1.

```angelscript
void main()
{
date_time deadline(2026, 12, 24);
date_time today(2026, 12, 1);
bool in_time = today < deadline; // true
}
```

[Back to contents](#contents)
