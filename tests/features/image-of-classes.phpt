--TEST--
Threads share one image of the classes, but nothing that happens to a class
--FILE--
<?php
const BASE = 5;
interface HasName { const KIND = 'kind-' . BASE; public function name(): string; }
trait Counts {
    public static int $made = 0;
    public function count2(): int { static $n = 10; self::$made++; return ++$n; }
}
#[Attribute]
class Info { public function __construct(public string $text, public array $more = []) {} }
enum Level: int implements HasName {
    case Low = BASE - 4; case High = 9;
    const DEFAULT = self::High;
    public function name(): string { return strtolower($this->name); }
}
enum Plain { case A; case B; }
#[Info('parent', [Plain::B, BASE])]
abstract class Node implements HasName {
    use Counts;
    const LIST = [Level::Low, 'x' => [BASE, Plain::A]];
    protected static array $log = ['start'];
    public Level $level = Level::High;
    public array $data = [self::KIND => BASE + 1];
    public string $hooked { get => $this->hooked . '!'; set => trim($value); }
    public static function log(string $s): array { static::$log[] = $s; return self::$log; }
    abstract protected function id(): int;
}
final class Leaf extends Node {
    const FN = static function (int $x) { static $sum = 100; return $sum += $x; };
    const FCC = strtoupper(...);
    const OWN = parent::LIST['x'];
    public ?self $next = null;
    public function __construct(public readonly int $id = BASE * 2) {}
    protected function id(): int { return $this->id; }
    public function name(): string { return static::class . $this->id(); }
    public function __get($n) { return "magic $n"; }
}
class_alias('Leaf', 'Blatt');
function counter(Leaf|Plain $x = new Leaf(1)): string { static $n = 0; return $x::class . ++$n; }

/** Uses everything once, so a second call in the same thread gives other results. */
function describe(): string {
    $leaf = new Blatt;
    $leaf->hooked = ' h ';
    $leaf->next = new Leaf(3);
    $attr = (new ReflectionClass('Node'))->getAttributes()[0]->newInstance();
    $anon = new class extends ArrayObject { const X = Level::DEFAULT; };
    try { $leaf->level = Plain::A; } catch (TypeError) { $type = 'TypeError'; }
    return json_encode([
        $leaf->name(), $leaf->hooked, $leaf->missing, $leaf->data, $leaf->level->name(), $leaf->next->id, $type,
        $leaf->count2(), $leaf->count2(), Leaf::$made, Node::$made, Leaf::log('a'),
        Leaf::LIST === Node::LIST, Leaf::LIST['x'][1] === Plain::A, Leaf::OWN[0], (Leaf::FN)(1), (Leaf::FN)(1), (Leaf::FCC)('up'),
        Level::from(1)->name, Level::tryFrom(7), count(Level::cases()), Level::DEFAULT->name, Plain::B->name,
        $attr->text, $attr->more[0] === Plain::B, $attr->more[1], $anon::X->value, counter(), counter(Plain::A),
        is_subclass_of('Leaf', 'HasName'), $leaf instanceof Blatt, class_exists('LEAF', false), enum_exists('Level', false),
        (new ReflectionClass('Leaf'))->isFinal(), (string) (new ReflectionMethod('Node', 'log'))->getReturnType(),
        array_values(array_filter(get_declared_classes(), fn($c) => (new ReflectionClass($c))->isUserDefined() && !str_contains($c, '@'))),
    ]);
}
class T extends Thread {
    public $result; public $child; public $extra;
    public function __construct(public int $depth = 0) {}
    public function run() {
        $this->result = describe();
        if ($this->depth) { /* hands on what it got itself */
            $early = new T;
            $early->start();
            $early->join();
        }
        /* classes of this thread build on those of the image */
        if (!class_exists('Late', false)) eval('class Late extends Node { use Counts { count2 as c3; } const LIST = parent::LIST + [1 => 2];
            protected function id(): int { return 1; } public function name(): string { return "late"; } }');
        $late = new Late;
        $this->extra = json_encode([$late->c3(), $late->name(), count(Late::LIST), Late::$made, Node::$made, $late->level->name]);
        if ($this->depth) {
            $t = new T($this->depth - 1);
            $t->start();
            $t->join();
            /* the state of our classes is inherited, only made once more */
            $this->child = json_encode([$early->extra, class_exists('Late', false), json_decode($t->result)[9], $t->extra]);
        }
    }
}
$run = function (int $n, int $depth = 0) {
    $threads = $seen = [];
    for ($i = 0; $i < $n; $i++) { $threads[$i] = new T($depth); $threads[$i]->start(); }
    foreach ($threads as $t) { $t->join(); $seen[] = [$t->result, $t->extra, $t->child]; }
    if (count(array_unique($seen, SORT_REGULAR)) != 1) var_dump($seen);
    return $seen[0];
};

/* When two threads link the same class at the same time, OPcache keeps the result of one of
 * them and forgets to free that of the other, which debug builds report. So link them before. */
if (function_exists('opcache_get_status') && opcache_get_status(false)) $run(1);
$first = $run(8);
echo $first[0], "\n", $first[1], "\n";
var_dump(Leaf::$made, $run(8) === $first);     /* nothing came back, nothing was left behind */
var_dump(describe() === $first[0]);            /* the same in the main thread */
$second = $run(8);                             /* now with its evaluated constants and state */
var_dump($second[0] === $first[0], json_decode($second[0])[9], $run(4) === $second);
eval('class More extends Info {} function more() { return new More("more"); }');
var_dump(str_contains($run(1)[0], '"More"'));  /* a class that came later */
echo $run(2, 1)[2], "\n";
?>
--EXPECT--
["Leaf10","h!","magic missing",{"kind-5":6},"high",3,"TypeError",11,12,2,2,["start","a"],true,true,5,101,102,"UP","Low",null,2,"High","B","parent",true,5,9,"Leaf1","Plain2",true,true,true,true,true,"array",["Info","Level","Plain","Node","Leaf","T","blatt"]]
[11,"late",3,1,2,"High"]
int(0)
bool(true)
bool(true)
bool(false)
int(4)
bool(true)
bool(true)
["[11,\"late\",3,1,6,\"High\"]",true,6,"[12,\"late\",3,2,6,\"High\"]"]
