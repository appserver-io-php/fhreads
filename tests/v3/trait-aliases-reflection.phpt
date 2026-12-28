--TEST--
Trait aliases in reflection
--FILE--
<?php
trait Hello {
    public function world(): void {}
}

class Foo {
    use Hello { world as sun; }
}
$t = new class extends Thread {
    public function run() {
        $class = new ReflectionClass(new Foo());
        var_dump($class->getTraitAliases());
        var_dump($class->getTraitNames());
    }
};
$t->start() && $t->join();
?>
--EXPECT--
array(1) {
  ["sun"]=>
  string(12) "Hello::world"
}
array(1) {
  [0]=>
  string(5) "Hello"
}
