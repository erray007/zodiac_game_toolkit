// A small game to learn from: a window, a game loop, a menu inside that loop, typed text, and a door that opens by itself.
// It has no speech, so it prints what happens. Start it from a console with "zodiac run" and read the lines there.

string player = "traveller";
bool door_open = false;

// Every loop of the game calls this once in each round, so what must go on everywhere stands in one place.
void ui_frame()
{
// The pause lets the keys come in and the coroutines run, and leaves the processor to others.
wait(5);
// Alt+F4 and the close button only ask. The window stays open until the game ends, and this is the place to save first.
if(window_close_requested())
{
example_print("You close the window. Goodbye.");
exit();
}
}

// A coroutine: it runs next to main() and has waits of its own, also while the player is in the menu.
void open_door()
{
wait(3000);
door_open = true;
example_print("The door opens.");
}

// Returns the number of the chosen entry, or -1 after Escape.
// The menu has a loop of its own. The loop that called it goes on when the menu returns.
int menu(const array<string>&in entries)
{
int entry = 0;
example_print("Menu. Up and Down choose, Enter takes the choice, Escape goes back.");
example_print(entries[entry]);
while(!key_pressed(KEY_ESCAPE))
{
ui_frame();
const int before = entry;
// key_repeating and not key_pressed, so the choice moves on while an arrow is held.
if(key_repeating(KEY_DOWN)) entry = (entry + 1) % entries.length();
if(key_repeating(KEY_UP)) entry = (entry + entries.length() - 1) % entries.length();
// Say something only when it has changed, never in every round.
if(entry != before) example_print(entries[entry]);
// Asking for a press uses it up, so this Enter does nothing in the loop behind the menu.
if(key_pressed(KEY_RETURN)) return entry;
}
return -1;
}

// Returns what the player has typed up to Enter.
string type_text(const string&in question)
{
string text = "";
example_print(question);
// A letter arrives both as a key and as text. Forget old text here, and behind the loop the keys of the letters, which nobody has asked for.
clear_input();
while(!key_pressed(KEY_RETURN))
{
ui_frame();
const string before = text;
// The text and not the keys, because only the text knows the player's keyboard layout.
text += get_characters();
if(key_repeating(KEY_BACK) && text.length() > 0) text = text.left(text.length() - 1);
if(text != before) example_print(text == "" ? "Empty." : text);
}
clear_input();
return text;
}

void pause_menu()
{
const int chosen = menu({"Go on", "Change your name", "Quit"});
if(chosen == 1)
{
const string name = type_text("Type your name, then press Enter.");
if(name != "") player = name;
example_print("Your name is " + player + ".");
}
if(chosen == 2)
{
example_print("Goodbye.");
// Ends the whole game from here. There is no need to go back to main() first.
exit();
}
example_print("You stand in front of the door again.");
}

int main()
{
// The keys come through the window, so this game cannot go on without one. An exit code other than 0 tells who started it.
if(!show_window("Loop demo"))
{
example_print("The game could not open its window.");
return 1;
}
example_print("You stand in front of a closed door. Enter tries the door, Escape opens the menu.");
coroutine(open_door);
while(true)
{
ui_frame();
if(key_pressed(KEY_ESCAPE)) pause_menu();
if(key_pressed(KEY_RETURN))
{
if(door_open) break;
example_print("The door is still closed.");
}
}
example_print("You walk through the door. Well done, " + player + "!");
return 0;
}
