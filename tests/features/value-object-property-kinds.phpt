--TEST--
Plain objects with typed, readonly, uninitialized and dynamic properties
--FILE--
<?php
#[AllowDynamicProperties]
class Value {
    public int $typed = 1;
    public ?string $nullable = null;
    public string $uninitialized;
    public $unset = 'default';
    public function __construct(public readonly array $data, private float $f, public private(set) string $s = 's') {}
    public function f() { return $this->f; }
}

$t = new class extends Thread {
    public $value;

    public function run() {
        $v = $this->value;
        var_dump($v->typed, $v->nullable, $v->data, $v->f(), $v->s, $v->dynamic);
        var_dump((new ReflectionProperty($v, 'uninitialized'))->isInitialized($v), property_exists($v, 'uninitialized'));
        var_dump(isset($v->unset));
        try {
            $v->data = [];
        } catch (Error $e) {
            echo $e->getMessage(), "\n";
        }
        try {
            $v->typed = 'abc';
        } catch (TypeError $e) {
            echo $e->getMessage(), "\n";
        }
    }
};
$value = new Value(['x'], 0.5);
$value->typed = 7;
$value->dynamic = 'dyn';
unset($value->unset);
$t->value = $value;
$t->start();
$t->join();
?>
--EXPECT--
int(7)
NULL
array(1) {
  [0]=>
  string(1) "x"
}
float(0.5)
string(1) "s"
string(3) "dyn"
bool(false)
bool(true)
bool(false)
Cannot modify readonly property Value::$data
Cannot assign string to property Value::$typed of type int
