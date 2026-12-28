--TEST--
Constant expression as parameter default (bug #495)
--FILE--
<?php
class Test
{
    public static function get(
        string $classname,
        $view = \ReflectionProperty::IS_PUBLIC | \ReflectionProperty::IS_PROTECTED | self::MORE) {
        return $view === (\ReflectionProperty::IS_PUBLIC | \ReflectionProperty::IS_PROTECTED | 1024);
    }
    const MORE = PHP_INT_SIZE * 128;
}

$t = new class extends \Thread {
    public function run() {
        var_dump(Test::get(''));
        throw new \Exception();
    }
};

$t->start() && $t->join();
?>
--EXPECTF--
bool(true)

Fatal error: Uncaught Exception in %s:%d
Stack trace:
%A
  thrown in %s on line %d
