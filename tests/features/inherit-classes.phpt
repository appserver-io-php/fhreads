--TEST--
PTHREADS_INHERIT_CLASSES
--FILE--
<?php
interface Shape { const UNIT = 'cm'; public function area(): float; }
trait Named { private static int $count = 0; public function name(): string { self::$count++; return static::class . self::$count; } }
abstract class Base implements Shape { use Named; }
final class Square extends Base {
    public function __construct(private float $a = self::DEFAULT) {}
    const DEFAULT = 2.0 * 1;
    public function area(): float { return $this->a ** 2; }
}
#[Attribute]
class Info { public function __construct(public string $text) {} }
#[Info('attributed')]
class Attributed { public $new; public function __construct($x = new Info('default')) { $this->new = $x; } }

class T extends Thread {
    public function run() {
        if (!class_exists('Square')) {
            echo "not defined\n";
            return;
        }
        $s = new Square;
        var_dump($s->area(), $s->name(), $s->name(), $s instanceof Shape, Square::UNIT);
        var_dump((new ReflectionClass('Attributed'))->getAttributes()[0]->newInstance()->text, (new Attributed)->new->text);
    }
}
foreach ([PTHREADS_INHERIT_CLASSES, PTHREADS_INHERIT_ALL & ~PTHREADS_INHERIT_CLASSES] as $options) {
    $t = new T;
    $t->start($options);
    $t->join();
}
?>
--EXPECT--
float(4)
string(7) "Square1"
string(7) "Square2"
bool(true)
string(2) "cm"
string(10) "attributed"
string(7) "default"
not defined
