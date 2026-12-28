--TEST--
The autoloader decides about the class of a stored object, unless it is Threaded
--FILE--
<?php
class T extends Thread {
    public function __construct(public $store) {}
    public function run() {
        spl_autoload_register(function ($class) {
            echo "autoload $class\n";
            match ($class) {
                'Action' => eval('class Action extends Parents {
                    public $name = "default"; public $extra = "new here"; public int $typed;
                    private $secret = 0;
                    public function run() { return "woven $this->name $this->secret"; }
                }'),
                'Parents' => eval('class Parents {}'),
                'Suit' => eval('enum Suit { case Hearts; const WOVEN = true; }'),
                'Broken' => throw new LogicException('no Broken'),
                'Other' => eval('class Other { public string $n = ""; }'),
                default => null,
            };
        });
        $action = $this->store['list']['action'];
        var_dump($action->run(), $action);
        var_dump($this->store['list']['again'] instanceof Parents);
        var_dump($this->store['suit'] === Suit::Hearts, Suit::WOVEN);
        /* nobody else knows it */
        var_dump($this->store['unknown']->n);
        /* as before */
        var_dump($this->store['shared']->run());
        foreach (['broken', 'other'] as $key) {
            try {
                var_dump($this->store[$key]);
            } catch (Exception $e) {
                echo get_class($e), ': ', $e->getMessage(), "\n";
            }
        }
    }
}
class Action {
    public $name;
    private $secret = 7;
    public $gone = 1;
    public function __construct($name) { $this->name = $name; unset($this->gone); }
    public function run() { return 'original'; }
}
enum Suit { case Hearts; }
class Unknown { public $n = 1; }
class Broken {}
class Other { public int $n = 1; }
class Shared extends Threaded { public function run() { return 'copy'; } }

$store = new Threaded;
$store['list'] = ['action' => new Action('a'), 'again' => new Action('b')];
$store['suit'] = Suit::Hearts;
$store['unknown'] = new Unknown;
$store['shared'] = new Shared;
$store['broken'] = new Broken;
$store['other'] = new Other;
$t = new T($store);
$t->start(PTHREADS_INHERIT_NONE);
$t->join();
?>
--EXPECT--
autoload Action
autoload Parents
string(9) "woven a 7"
object(Action)#4 (3) {
  ["name"]=>
  string(1) "a"
  ["extra"]=>
  string(8) "new here"
  ["typed"]=>
  uninitialized(int)
  ["secret":"Action":private]=>
  int(7)
}
bool(true)
autoload Suit
bool(true)
bool(true)
autoload Unknown
int(1)
string(4) "copy"
autoload Broken
LogicException: no Broken
autoload Other
RuntimeException: fhreads found a different class named Other in this thread
