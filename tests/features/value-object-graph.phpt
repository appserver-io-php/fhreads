--TEST--
Plain object graphs with cycles and shared nodes
--FILE--
<?php
class Node {
    public $name;
    public $links = [];
    private $secret;
    protected ?Node $parent = null;

    public function __construct($name, ?Node $parent = null) {
        $this->name = $name;
        $this->parent = $parent;
        $this->secret = "secret of $name";
    }
    public function parent() { return $this->parent; }
    public function secret() { return $this->secret; }
}

class T extends Thread {
    public $root;
    public $result;

    public function run() {
        $root = $this->root;
        var_dump($root->links['left']->parent() === $root);
        var_dump($root->links['left']->links['shared'] === $root->links['right']->links['shared']);
        var_dump($root->links['self'] === $root);
        var_dump($root->links['right']->secret());
        $shared = $root->links['left']->links['shared'];
        $shared->name = 'changed';
        var_dump($root->links['right']->links['shared']->name);
        $this->result = $root;
    }
}

$root = new Node('root');
$left = new Node('left', $root);
$right = new Node('right', $root);
$shared = new Node('shared', $left);
$left->links['shared'] = $shared;
$right->links['shared'] = $shared;
$root->links = ['left' => $left, 'right' => $right, 'self' => $root];

$t = new T;
$t->root = $root;
$t->start();
$t->join();

$result = $t->result;
var_dump($shared->name, $result->links['right']->links['shared']->name);
var_dump($result->links['self'] === $result, $result === $root);
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
string(15) "secret of right"
string(7) "changed"
string(6) "shared"
string(7) "changed"
bool(true)
bool(false)
