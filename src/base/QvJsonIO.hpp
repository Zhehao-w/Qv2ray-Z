/*
MIT License

Copyright (c) 2020 Qv2ray Workgroup

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

#include <initializer_list>
#include <type_traits>
#include <variant>

class QJsonIO
{
    using Key = std::variant<QString, qsizetype>;
    using Path = std::initializer_list<Key>;

  public:
    static inline const QJsonValue Undefined = QJsonValue::Undefined;

    static QJsonValue GetValue(QJsonValue value, Path path, const QJsonValue &defaultValue = Undefined)
    {
        for (const auto &key : path)
            value = ReadChild(value, key);
        return value.isUndefined() ? defaultValue : value;
    }

    template<typename... Keys>
    static QJsonValue GetValue(const QJsonValue &parent, const Keys &...keys)
    {
        return GetValue(parent, Path{ keys... });
    }

    template<typename Parent>
    static void SetValue(Parent &parent, const QJsonValue &value, Path path)
    {
        const auto updated = WriteValue(parent, value, path.begin(), path.end());
        if constexpr (std::is_base_of_v<QJsonObject, Parent>)
            static_cast<QJsonObject &>(parent) = updated.toObject();
        else
            static_cast<QJsonArray &>(parent) = updated.toArray();
    }

    template<typename Parent, typename... Keys>
    static void SetValue(Parent &parent, const QJsonValue &value, const Keys &...keys)
    {
        SetValue(parent, value, Path{ keys... });
    }

  private:
    static QJsonValue ReadChild(const QJsonValue &parent, const Key &key)
    {
        if (const auto *index = std::get_if<qsizetype>(&key))
            return parent.toArray().at(*index);
        return parent.toObject().value(std::get<QString>(key));
    }

    static QJsonValue WriteValue(const QJsonValue &parent, const QJsonValue &value, Path::const_iterator key, Path::const_iterator end)
    {
        if (key == end)
            return value;

        const auto child = WriteValue(ReadChild(parent, *key), value, key + 1, end);
        if (const auto *index = std::get_if<qsizetype>(&*key))
        {
            auto array = parent.toArray();
            while (array.size() <= *index)
                array.append(QJsonValue::Null);
            array[*index] = child;
            return array;
        }

        auto object = parent.toObject();
        object[std::get<QString>(*key)] = child;
        return object;
    }
};
