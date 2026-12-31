/**
 * @file nested_base.cpp
 * @brief Check sibling base lookup under [temp.inst] and [conv.ptr].
 * @verifies REQ-CPP23-13.8-01-L06
 */
template <class T> struct Chain {
    struct Link {
        int key;
    };
    struct Prefix {
        long pad;
    };
    struct Node : Prefix, Link {
        T value;
    };
    struct Position {
        Link* link;
        explicit Position(Link* p)
            : link(p)
        {
        }
    };
    Position locate(Node* node)
    {
        return Position(node);
    }
};

int main()
{
    Chain<int> chain;
    Chain<int>::Node node;
    node.pad = 1;
    node.key = 7;
    return chain.locate(&node).link->key == 7 ? 0 : 1;
}
