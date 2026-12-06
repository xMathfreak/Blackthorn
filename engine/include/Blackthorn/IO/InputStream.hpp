#pragma once

#include <cstddef>
#include <span>

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Types/Numeric.hpp"

namespace Blackthorn::IO {

/**
 * @class InputStream
 * @brief Abstract, seekable source of bytes.
 *
 * Provides incremental access to a byte sequence without requiring
 * the entire sequence to be loaded into memory.
 */
class BLACKTHORN_API InputStream {
public:
	virtual ~InputStream() = default;

	/// Total uncompressed size of the stream, in bytes.
	[[nodiscard]] virtual U64 size() const = 0;

	/// Current read position.
	[[nodiscard]] virtual U64 tell() const = 0;

	/**
	 * @brief Moves the read position to @p offset, from the start of the stream.
	 * @return false if @p offset is past the end, or the seek failed.
	 */
	virtual bool seek(U64 offset) = 0;

	/**
	 * @brief Reads up to dst.size() bytes at the current position.
	 * @return The number of bytes read. 0 means end of stream or an error; check ok().
	 */
	virtual size_t read(std::span<U8> dst) = 0;

	/// False once an I/O error has occurred. Stays false for the rest of the stream's life.
	[[nodiscard]] virtual bool ok() const = 0;
};


} // namespace Blackthorn::IO