--TEST--
Constant expression in a static variable (bug #564)
--FILE--
<?php
namespace any\name\space {
    class Test extends \Thread {
        const KEY = '';

        public function run() {
            static $arrConst = [self::KEY => true];

            var_dump($arrConst);
        }
    }
}

namespace {
    use any\name\space\Test;

    $objTest = new Test();
    $objTest->start();
    $objTest->join();
}
?>
--EXPECT--
array(1) {
  [""]=>
  bool(true)
}
