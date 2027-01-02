// A menu whose states name each other, and a funcdef that gives one declared after it.
funcdef damage@ weapon(int level);
funcdef int damage(int distance);
funcdef state@ state(int step);
weapon@ weapons=given;
int near(int distance){return 10-distance;}
damage@ given(int level){return level>0?@near:null;}
int steps=0;
state@ title(int step){++steps;return step>0?@play:null;}
state@ play(int step){steps+=10;return @title;}
int main()
{
state@ now=title;
for(int step=2;now !is null;--step)@now=now(step);
return steps+weapons(1)(4);
}
