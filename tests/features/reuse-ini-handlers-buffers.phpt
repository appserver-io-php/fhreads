--TEST--
Nothing of a finished thread is visible in the next one: ini, handlers, buffers
--FILE--
<?php
class T extends Thread {
    public $result;

    public function run() {
        $previousError = set_error_handler(function () { echo "leaked error handler\n"; return true; });
        $previousException = set_exception_handler(function ($e) { echo 'handled ', $e->getMessage(), "\n"; });
        $this->result = [
            ini_get('user_agent'), error_reporting() === E_ALL, ob_get_level(),
            $previousError === null, $previousException === null,
        ];
        ini_set('user_agent', 'leak');
        error_reporting(0);
        chdir('/');
        ob_start(function ($s) { return strtoupper($s); });
        echo "buffered\n";
        throw new Exception('x');
    }
}
$cwd = getcwd();
for ($i = 0; $i < 3; $i++) {
    $t = new T;
    $t->start();
    $t->join();
    echo json_encode($t->result), "\n";
}
var_dump(ini_get('user_agent'), error_reporting() === E_ALL, ob_get_level(), getcwd() === $cwd);
echo "not upper case\n";
?>
--EXPECT--
BUFFERED
HANDLED X
["",true,0,true,true]
BUFFERED
HANDLED X
["",true,0,true,true]
BUFFERED
HANDLED X
["",true,0,true,true]
string(0) ""
bool(true)
int(0)
bool(true)
not upper case
