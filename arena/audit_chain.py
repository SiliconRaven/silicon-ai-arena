"""Compatibility entry point. New integrations should use arena.audit."""
from arena.audit import check, compare_verified, main, validate, verify

if __name__ == '__main__':
    main()
