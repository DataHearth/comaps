package app.organicmaps;

import android.content.SharedPreferences;
import androidx.annotation.Nullable;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

public final class MemoryPreferences implements SharedPreferences
{
  public final Map<String, Object> mValues = new HashMap<>();

  @Override
  public Map<String, ?> getAll()
  {
    return new HashMap<>(mValues);
  }

  @Nullable
  @Override
  public String getString(String key, @Nullable String defValue)
  {
    final Object value = mValues.get(key);
    return value == null ? defValue : (String) value;
  }

  @Nullable
  @Override
  public Set<String> getStringSet(String key, @Nullable Set<String> defValues)
  {
    throw new UnsupportedOperationException();
  }

  @Override
  public int getInt(String key, int defValue)
  {
    throw new UnsupportedOperationException();
  }

  @Override
  public long getLong(String key, long defValue)
  {
    throw new UnsupportedOperationException();
  }

  @Override
  public float getFloat(String key, float defValue)
  {
    throw new UnsupportedOperationException();
  }

  @Override
  public boolean getBoolean(String key, boolean defValue)
  {
    final Object value = mValues.get(key);
    return value == null ? defValue : (Boolean) value;
  }

  @Override
  public boolean contains(String key)
  {
    return mValues.containsKey(key);
  }

  @Override
  public Editor edit()
  {
    return new MemoryEditor();
  }

  @Override
  public void registerOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener listener)
  {}

  @Override
  public void unregisterOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener listener)
  {}

  private final class MemoryEditor implements Editor
  {
    private final Map<String, Object> mPut = new HashMap<>();
    private final Set<String> mRemoved = new HashSet<>();

    @Override
    public Editor putString(String key, @Nullable String value)
    {
      mPut.put(key, value);
      return this;
    }

    @Override
    public Editor putStringSet(String key, @Nullable Set<String> values)
    {
      throw new UnsupportedOperationException();
    }

    @Override
    public Editor putInt(String key, int value)
    {
      throw new UnsupportedOperationException();
    }

    @Override
    public Editor putLong(String key, long value)
    {
      throw new UnsupportedOperationException();
    }

    @Override
    public Editor putFloat(String key, float value)
    {
      throw new UnsupportedOperationException();
    }

    @Override
    public Editor putBoolean(String key, boolean value)
    {
      mPut.put(key, value);
      return this;
    }

    @Override
    public Editor remove(String key)
    {
      mRemoved.add(key);
      return this;
    }

    @Override
    public Editor clear()
    {
      throw new UnsupportedOperationException();
    }

    @Override
    public boolean commit()
    {
      apply();
      return true;
    }

    @Override
    public void apply()
    {
      for (String key : mRemoved)
        mValues.remove(key);
      mValues.putAll(mPut);
    }
  }
}
