--TEST--
PTHREADS_INHERIT_COMMENTS
--FILE--
<?php
/** class comment */
class T extends Thread {
    /** property comment */
    public $p;
    /** constant comment */
    const C = 1;
    /** method comment */
    public function run() {
        $class = new ReflectionClass($this);
        var_dump($class->getDocComment(), $class->getProperty('p')->getDocComment(),
            $class->getReflectionConstant('C')->getDocComment(), $class->getMethod('run')->getDocComment(),
            (new ReflectionFunction('f'))->getDocComment());
    }
}
/** function comment */
function f() {}

$t = new T;
$t->start(PTHREADS_INHERIT_CLASSES | PTHREADS_INHERIT_FUNCTIONS | PTHREADS_INHERIT_COMMENTS);
$t->join();
?>
--EXPECT--
string(20) "/** class comment */"
string(23) "/** property comment */"
string(23) "/** constant comment */"
string(21) "/** method comment */"
string(23) "/** function comment */"
