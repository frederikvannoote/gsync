/**
 * @file storageformat.h
 * @brief Enumerates supported on-disk storage formats for file data in the .gsync package.
 */

#pragma once

#include <QString>


/**
 * @enum StorageFormat
 * @brief Supported storage formats for archived file contents.
 */
enum class StorageFormat
{
    /// Raw (uncompressed, unencrypted) file contents
    RAW,

    /// Encrypted file contents
    ENCRYPTED
};

/**
 * @brief Convert a StorageFormat to a human-readable string.
 */
static QString toString(StorageFormat format)
{
    switch (format)
    {
    case StorageFormat::RAW:
        return "RAW";
    case StorageFormat::ENCRYPTED:
        return "ENCRYPTED";
    default:
        return "RAW";
    }
}
