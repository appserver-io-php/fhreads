--TEST--
private, protected and asymmetric visibility have their normal meaning
--FILE--
<?php
class Base extends Threaded {
    private $private = 'private';
    protected $protected = 'protected';
    public private(set) string $asymmetric = 'asymmetric';

    public function read() {
        return [$this->private, $this->protected, $this->asymmetric];
    }
    public function change() {
        $this->private = 'private 2';
        $this->protected = 'protected 2';
        $this->asymmetric = 'asymmetric 2';
    }
}
class Child extends Base {
    public function readProtected() {
        return $this->protected;
    }
}

$o = new Child;
foreach ([
    fn() => $o->protected,
    fn() => $o->protected = 1,
    fn() => $o->asymmetric = 'x',
] as $f) {
    try {
        $f();
        echo "accepted\n";
    } catch (Error $e) {
        echo $e->getMessage(), "\n";
    }
}
$b = new Base;
try {
    $b->private;
} catch (Error $e) {
    echo $e->getMessage(), "\n";
}
var_dump(isset($o->protected), $o->asymmetric);
$o->change();
echo implode(', ', $o->read()), "\n", $o->readProtected(), "\n";
/* all of them are members */
var_dump(count($o));
?>
--EXPECTF--
Cannot access protected property Child::$protected
Cannot access protected property Child::$protected
Cannot modify private(set) property %s::$asymmetric from global scope
Cannot access private property Base::$private
bool(false)
string(10) "asymmetric"
private 2, protected 2, asymmetric 2
protected 2
int(3)
