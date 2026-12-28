--TEST--
Two threads know the parent and the interface of a class from different files
--FILE--
<?php
/* With OPcache each file has its own classes in shared memory. */
$dir = __DIR__ . '/class-from-two-files';
@mkdir("$dir/a", 0777, true);
@mkdir("$dir/b", 0777, true);
$library = [
    'Face' => 'interface Face { const LIMIT = 5; function name(): string; }',
    'Side' => 'interface Side extends Face {}',
    'Base' => 'abstract class Base extends Threaded implements Side {
        const TWICE = 2 * self::LIMIT;
        public $value = self::TWICE;
        private $secret = "s";
        protected static $made = 0;
        public static function make() { static::$made++; $o = new static; return $o; }
        public function secret() { return $this->secret; }
        public function made() { return self::$made; }
    }',
];
foreach ($library as $name => $code) foreach (['a', 'b'] as $d) file_put_contents("$dir/$d/$name.php", "<?php\n$code\n");
file_put_contents("$dir/a/Impl.php", '<?php
class Impl extends Base {
    public function __construct(public $data = [1, 2]) {}
    public function name(): string { static $n = 0; $n++; return __CLASS__ . $n . self::TWICE . static::LIMIT; }
    public function same(Face $other): bool { return $other instanceof self; }
}');
file_put_contents("$dir/a/Plain.php", '<?php
final class Plain implements Side {
    public $x = self::LIMIT;
    public function name(): string { return "plain" . $this->x; }
}');
/* OPcache does not take files that have just been written */
foreach (glob("$dir/*/*.php") as $f) touch($f, time() - 1000);

class T extends Thread {
    public function __construct(public $dir, public $first, public $store) {}
    public function run() {
        $dirs = [$this->dir . '/' . $this->first, $this->dir . '/a'];
        spl_autoload_register(function ($c) use ($dirs) {
            foreach ($dirs as $d) if (is_file("$d/$c.php")) { require "$d/$c.php"; return; }
        });
        if ($this->first === 'a') {
            $o = Impl::make();
            $this->store['impl'] = $o;
            $this->store['plain'] = new Plain;
            return;
        }
        $face = fn (Face $f, Side $s) => $f->name();
        interface_exists('Side');
        $o = $this->store['impl'];
        echo $face($o, $o), ' ', $face($o, $o), "\n";
        var_dump($o instanceof Base, $o instanceof Side, is_a($o, 'Face'), is_subclass_of($o, 'Base'));
        var_dump($o->secret(), $o->value, $o->data[1], $o->same($o), Impl::make()->made());
        $p = $this->store['plain'];
        var_dump($face($p, $p), get_object_vars($p));
        /* and back into the store */
        $this->store['again'] = $p;
        $this->store['new'] = new Impl([3]);
        var_dump(basename(dirname((new ReflectionClass('Face'))->getFileName())));
    }
}
for ($i = 0; $i < 3; $i++) {
    $store = new Threaded;
    foreach (['a', 'b'] as $first) {
        $t = new T($dir, $first, $store);
        $t->start(PTHREADS_INHERIT_NONE | PTHREADS_INHERIT_FUNCTIONS);
        ob_start();
        $t->join();
        ob_end_flush();
    }
}
?>
--CLEAN--
<?php
$dir = __DIR__ . '/class-from-two-files';
foreach (glob("$dir/*/*.php") as $f) unlink($f);
@rmdir("$dir/a"); @rmdir("$dir/b"); @rmdir($dir);
?>
--EXPECT--
Impl1105 Impl2105
bool(true)
bool(true)
bool(true)
bool(true)
string(1) "s"
int(10)
int(2)
bool(true)
int(2)
string(6) "plain5"
array(1) {
  ["x"]=>
  int(5)
}
string(1) "b"
Impl1105 Impl2105
bool(true)
bool(true)
bool(true)
bool(true)
string(1) "s"
int(10)
int(2)
bool(true)
int(2)
string(6) "plain5"
array(1) {
  ["x"]=>
  int(5)
}
string(1) "b"
Impl1105 Impl2105
bool(true)
bool(true)
bool(true)
bool(true)
string(1) "s"
int(10)
int(2)
bool(true)
int(2)
string(6) "plain5"
array(1) {
  ["x"]=>
  int(5)
}
string(1) "b"
