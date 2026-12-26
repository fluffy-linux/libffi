/* -----------------------------------------------------------------------
   ffi_linux.c - for WebAssembly programs of Linux (wasm64-linux-gnu)

   Permission is hereby granted, free of charge, to any person obtaining
   a copy of this software and associated documentation files (the
   ``Software''), to deal in the Software without restriction, including
   without limitation the rights to use, copy, modify, merge, publish,
   distribute, sublicense, and/or sell copies of the Software, and to
   permit persons to whom the Software is furnished to do so, subject to
   the following conditions:

   The above copyright notice and this permission notice shall be included
   in all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED ``AS IS'', WITHOUT WARRANTY OF ANY KIND,
   EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
   MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
   NONINFRINGEMENT.  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
   HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
   WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
   DEALINGS IN THE SOFTWARE.
   ----------------------------------------------------------------------- */

/* There every function that can be called by its address has one type: sixteen
   words of 64 bits that give another one.  The linker sees to that, so that a
   call by another type than the function's works as on every other machine.  A
   smaller number is the lower part of its word.  Of more than sixteen words, the
   sixteenth and those behind it lie in memory, and their address takes the
   sixteenth's place.  So a call by a type that is known only at run time is
   plain C, and so are closures: a stock of functions that differ in nothing but
   their number.  */

#include <ffi.h>
#include <ffi_common.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>

typedef uint64_t word;

/* X (0), X (1) ... with commas between them.  */
#define SIXTEEN(X) \
  X (0), X (1), X (2), X (3), X (4), X (5), X (6), X (7), \
  X (8), X (9), X (10), X (11), X (12), X (13), X (14), X (15)
#define PARAMETER(i) word a##i
#define ARGUMENT(i) a##i
#define ELEMENT(i) a[i]
enum { WORDS = 16 };

/* A structure with nothing in it but one number travels as that number, any
   other by the address of a copy.  */
static const ffi_type *
unwrapped (const ffi_type *t)
{
  while (t->type == FFI_TYPE_STRUCT)
    {
      const ffi_type *only = NULL;
      for (ffi_type **e = t->elements; e != NULL && *e != NULL; e++)
	if ((*e)->size != 0)
	  {
	    if (only != NULL)
	      return t;
	    only = *e;
	  }
      if (only == NULL || only->size != t->size)
	return t;
      t = only;
    }
  return t;
}

/* How many words an argument of type T takes.  Numbers of 128 bits take two.  */
static unsigned
words (const ffi_type *t)
{
  t = unwrapped (t);
  if (t->type == FFI_TYPE_VOID || (t->type == FFI_TYPE_STRUCT && t->size == 0))
    return 0;
  return t->type != FFI_TYPE_STRUCT && t->size > sizeof (word) ? 2 : 1;
}

/* Does a function give its result through the address in its first word?  */
static int
returned_by_address (const ffi_type *t)
{
  return unwrapped (t)->size > sizeof (word)
	 || (unwrapped (t)->type == FFI_TYPE_STRUCT && t->size != 0);
}

ffi_status FFI_HIDDEN
ffi_prep_cif_machdep (ffi_cif *cif)
{
  unsigned n = returned_by_address (cif->rtype);

  cif->nfixedargs = cif->nargs;
  for (unsigned i = 0; i < cif->nargs; i++)
    n += words (cif->arg_types[i]);
  cif->bytes = n * sizeof (word);
  return FFI_OK;
}

/* The arguments behind "..." lie in memory, and one more word says where.
   (CIF->bytes: how many words there are, with that one.)  */
ffi_status FFI_HIDDEN
ffi_prep_cif_machdep_var (ffi_cif *cif, unsigned nfixedargs,
			  unsigned ntotalargs)
{
  unsigned n = returned_by_address (cif->rtype) + 1;

  cif->nfixedargs = nfixedargs;
  cif->flags |= 1;
  for (unsigned i = 0; i < nfixedargs; i++)
    n += words (cif->arg_types[i]);
  cif->bytes = n * sizeof (word);
  return FFI_OK;
}

/* Puts an argument into its words.  */
static void
put (word *to, const ffi_type *type, void *value)
{
  const ffi_type *t = unwrapped (type);

  switch (t->type)
    {
    case FFI_TYPE_SINT8: *to = (uint32_t) *(int8_t *) value; break;
    case FFI_TYPE_SINT16: *to = (uint32_t) *(int16_t *) value; break;
    case FFI_TYPE_STRUCT: *to = (word) value; break;
    default: memcpy (to, value, t->size);
    }
}

void
ffi_call (ffi_cif *cif, void (*fn) (void), void *rvalue, void **avalue)
{
  size_t size = MAX (cif->bytes, WORDS * sizeof (word));
  word *a = memset (alloca (size), 0, size);
  unsigned n = 0;
  size_t behind = 0;

  if (rvalue == NULL)
    rvalue = alloca (cif->rtype->size + sizeof (word));
  if (returned_by_address (cif->rtype))
    a[n++] = (word) rvalue;

  /* What lies behind "...": 8 bytes for each argument, or its 16, aligned.  */
  for (unsigned i = cif->nfixedargs; i < cif->nargs; i++)
    behind += 2 * sizeof (word) * words (cif->arg_types[i]);
  char *memory = behind ? (char *) FFI_ALIGN (alloca (behind + 16), 16) : NULL;
  char *next = memory;

  for (unsigned i = 0; i < cif->nargs; i++)
    {
      const ffi_type *t = cif->arg_types[i];
      void *value = avalue[i];

      /* The function may change its copy.  */
      if (unwrapped (t)->type == FFI_TYPE_STRUCT && t->size != 0)
	value = memcpy ((void *) FFI_ALIGN (alloca (t->size + t->alignment),
					    t->alignment), value, t->size);
      if (i < cif->nfixedargs)
	{
	  if (words (t) != 0)
	    put (&a[n], t, value);
	  n += words (t);
	}
      else if (words (t) != 0)
	{
	  if (words (t) == 2)
	    next = (char *) FFI_ALIGN (next, 16);
	  memset (next, 0, sizeof (word));
	  put ((word *) next, t, value);
	  next += words (t) * sizeof (word);
	}
    }
  if (cif->flags & 1)
    a[n] = (word) memory;

  if (size > WORDS * sizeof (word))
    {
      word *rest = memcpy (alloca (size), &a[WORDS - 1],
			   size - (WORDS - 1) * sizeof (word));
      a[WORDS - 1] = (word) rest;
    }
  word r = ((word (*) (SIXTEEN (PARAMETER))) fn) (SIXTEEN (ELEMENT));

  if (returned_by_address (cif->rtype))
    return;
  /* A whole number that is smaller than ffi_arg is returned as one.  */
  switch (cif->rtype->type)
    {
    case FFI_TYPE_VOID: break;
    case FFI_TYPE_UINT8: *(ffi_arg *) rvalue = (uint8_t) r; break;
    case FFI_TYPE_SINT8: *(ffi_sarg *) rvalue = (int8_t) r; break;
    case FFI_TYPE_UINT16: *(ffi_arg *) rvalue = (uint16_t) r; break;
    case FFI_TYPE_SINT16: *(ffi_sarg *) rvalue = (int16_t) r; break;
    case FFI_TYPE_UINT32: *(ffi_arg *) rvalue = (uint32_t) r; break;
    case FFI_TYPE_INT:
    case FFI_TYPE_SINT32: *(ffi_sarg *) rvalue = (int32_t) r; break;
    default: memcpy (rvalue, &r, cif->rtype->size);
    }
}

/* Closures.  Nobody can make a function at run time here, but there can be a
   stock of them.  Each knows its number, and by that its closure.  */
enum { STOCK = 1024 };
static ffi_closure *closures[STOCK];

static word
run (unsigned number, SIXTEEN (PARAMETER))
{
  word first[WORDS] = { SIXTEEN (ARGUMENT) }, *a = first;
  ffi_closure *closure = closures[number];
  ffi_cif *cif = closure->cif;
  void **avalue = alloca (cif->nargs * sizeof (void *));
  word result[2] = { 0 };
  void *rvalue = result;
  unsigned n = 0;
  char *next = NULL;

  if (cif->bytes > sizeof (first))
    {
      const size_t numbers = (WORDS - 1) * sizeof (word);
      a = memcpy (alloca (cif->bytes), first, numbers);
      memcpy (&a[WORDS - 1], (void *) first[WORDS - 1], cif->bytes - numbers);
    }
  if (returned_by_address (cif->rtype))
    rvalue = (void *) a[n++];
  for (unsigned i = 0; i < cif->nargs; i++)
    {
      const ffi_type *t = cif->arg_types[i];
      word *from = &a[n];

      if (i < cif->nfixedargs)
	n += words (t);
      else
	{
	  if (i == cif->nfixedargs)
	    next = (char *) a[n];
	  if (words (t) == 2)
	    next = (char *) FFI_ALIGN (next, 16);
	  from = (word *) next;
	  next += words (t) * sizeof (word);
	}
      if (unwrapped (t)->type == FFI_TYPE_STRUCT && t->size != 0)
	avalue[i] = (void *) *from;
      else if (words (t) == 2)
	avalue[i] = memcpy ((void *) FFI_ALIGN (alloca (32), 16), from, 16);
      else
	avalue[i] = from;
    }
  closure->fun (cif, rvalue, avalue, closure->user_data);
  return result[0];
}

/* The functions number 0x000 to 0x3ff.  */
#define FUNCTION(i) \
  static word function_##i (SIXTEEN (PARAMETER)) \
  { return run (0x##i, SIXTEEN (ARGUMENT)); }
#define NAME(i) function_##i,
#define ALL_0(X, i) \
  X (i##0) X (i##1) X (i##2) X (i##3) X (i##4) X (i##5) X (i##6) X (i##7) \
  X (i##8) X (i##9) X (i##a) X (i##b) X (i##c) X (i##d) X (i##e) X (i##f)
#define ALL_1(X, i) \
  ALL_0 (X, i##0) ALL_0 (X, i##1) ALL_0 (X, i##2) ALL_0 (X, i##3) \
  ALL_0 (X, i##4) ALL_0 (X, i##5) ALL_0 (X, i##6) ALL_0 (X, i##7) \
  ALL_0 (X, i##8) ALL_0 (X, i##9) ALL_0 (X, i##a) ALL_0 (X, i##b) \
  ALL_0 (X, i##c) ALL_0 (X, i##d) ALL_0 (X, i##e) ALL_0 (X, i##f)
#define ALL(X) ALL_1 (X, 0) ALL_1 (X, 1) ALL_1 (X, 2) ALL_1 (X, 3)

ALL (FUNCTION)
static word (*const functions[STOCK]) (SIXTEEN (PARAMETER)) = { ALL (NAME) };

void *
ffi_closure_alloc (size_t size, void **code)
{
  ffi_closure *closure = malloc (size);

  for (unsigned i = 0; closure != NULL && i < STOCK; i++)
    if (closures[i] == NULL
	&& __sync_bool_compare_and_swap (&closures[i], NULL, closure))
      {
	*code = (void *) functions[i];
	return closure;
      }
  free (closure);
  return NULL;
}

void
ffi_closure_free (void *closure)
{
  for (unsigned i = 0; i < STOCK; i++)
    if (closures[i] == closure)
      {
	__sync_bool_compare_and_swap (&closures[i], (ffi_closure *) closure,
				      NULL);
	break;
      }
  free (closure);
}

/* CODELOC must come from ffi_closure_alloc: memory can't be a function.  */
ffi_status
ffi_prep_closure_loc (ffi_closure *closure, ffi_cif *cif,
		      void (*fun) (ffi_cif *, void *, void **, void *),
		      void *user_data, void *codeloc)
{
  if (cif->abi <= FFI_FIRST_ABI || cif->abi >= FFI_LAST_ABI)
    return FFI_BAD_ABI;
  for (unsigned i = 0; i < STOCK; i++)
    if (closures[i] == closure && codeloc == (void *) functions[i])
      {
	closure->cif = cif;
	closure->fun = fun;
	closure->user_data = user_data;
	return FFI_OK;
      }
  return FFI_BAD_ABI;
}
